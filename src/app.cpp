#include "lyrics_pot/app.hpp"

#include "lyrics_pot/http_client.hpp"
#include "lyrics_pot/json_codec.hpp"
#include "lyrics_pot/lrc_codec.hpp"
#include "lyrics_pot/lyricsfile_codec.hpp"
#include "lyrics_pot/provider.hpp"
#include "lyrics_pot/text_utils.hpp"
#include "lyrics_pot/ttml_codec.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

namespace lyrics_pot {

namespace {

std::optional<int64_t> parseDurationArgMs(const std::string& val) {
  std::string s = text_utils::toLowerAscii(text_utils::trim(val));
  if (s.empty()) return std::nullopt;
  try {
    if (s.size() > 2 && s.substr(s.size() - 2) == "ms") {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 2))));
    }
    if (!s.empty() && s.back() == 's') {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 1)) * 1000.0));
    }
    return static_cast<int64_t>(std::llround(std::stod(s) * 1000.0));
  } catch (...) {
    return std::nullopt;
  }
}

bool parseBoolFlagValue(const std::string& val, bool default_val = true) {
  std::string l = text_utils::toLowerAscii(text_utils::trim(val));
  if (l.empty()) return default_val;
  if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
  if (l == "0" || l == "false" || l == "no" || l == "off") return false;
  return default_val;
}

bool isValidFormatName(const std::string& fmt) {
  std::string f = text_utils::toLowerAscii(text_utils::trim(fmt));
  return f == "any" || f == "lrc" || f == "elrc" || f == "ttml" ||
         f == "txt" || f == "plain" || f == "unsynced" ||
         f == "json" || f == "yaml" || f == "lyricsfile";
}

void printConfigSummary(const EnvConfig& cfg, std::ostream& os) {
  os << "Active .env file: " << (cfg.fileFound() ? cfg.loadedPath() : "(none, using defaults)") << "\n";
  os << "PROVIDERS_ORDER=" << cfg.getString("PROVIDERS_ORDER", "local,ttml,lrclib,lrcred,netease,spotify,genius") << "\n";
  os << "DEFAULT_FORMAT=" << cfg.getString("DEFAULT_FORMAT", "any") << "\n";
  os << "DEFAULT_ENHANCED=" << (cfg.getBool("DEFAULT_ENHANCED", false) ? "true" : "false") << "\n";
  os << "ALLOW_FALLBACK=" << (cfg.getBool("ALLOW_FALLBACK", false) ? "true" : "false") << "\n";
  os << "LRCLIB_BASE_URL=" << cfg.getString("LRCLIB_BASE_URL", "https://lrclib.net")
     << " (enabled=" << (cfg.getBool("PROVIDER_LRCLIB_ENABLED", true) ? "true" : "false") << ")\n";
  os << "LRCRED_BASE_URL=" << cfg.getString("LRCRED_BASE_URL", "https://lrc.red")
     << " (enabled=" << (cfg.getBool("PROVIDER_LRCRED_ENABLED", true) ? "true" : "false") << ")\n";
  os << "NETEASE_BASE_URL=" << cfg.getString("NETEASE_BASE_URL", "https://music.xianqiao.wang/neteaseapiv2")
     << " (enabled=" << (cfg.getBool("PROVIDER_NETEASE_ENABLED", true) ? "true" : "false") << ")\n";
  os << "SPOTIFY_BASE_URL=" << cfg.getString("SPOTIFY_BASE_URL", "https://spclient.wg.spotify.com")
     << " (enabled=" << (cfg.getBool("PROVIDER_SPOTIFY_ENABLED", false) ? "true" : "false") << ")\n";
  os << "GENIUS_API_BASE_URL=" << cfg.getString("GENIUS_API_BASE_URL", "https://genius.com/api")
     << " (enabled=" << (cfg.getBool("PROVIDER_GENIUS_ENABLED", true) ? "true" : "false") << ")\n";
  os << "PROVIDER_TTML_ENABLED=" << (cfg.getBool("PROVIDER_TTML_ENABLED", false) ? "true" : "false") << "\n";
  os << "PROVIDER_LOCAL_ENABLED=" << (cfg.getBool("PROVIDER_LOCAL_ENABLED", true) ? "true" : "false")
     << " (LOCAL_CACHE_DIR=" << cfg.getString("LOCAL_CACHE_DIR", ".cache/lyrics") << ")\n";
}

void resolveEffectiveOptions(QueryOptions& opts, const EnvConfig& cfg) {
  if (!opts.format_overridden) {
    opts.format = parseOutputFormat(cfg.getString("DEFAULT_FORMAT", "any"));
  }
  if (!opts.enhanced_overridden) {
    opts.enhanced = cfg.getBool("DEFAULT_ENHANCED", false);
  }
  if (opts.format == OutputFormat::Elrc) {
    opts.enhanced = true;
  }
  if (!opts.verbose) {
    opts.verbose = cfg.getBool("DEBUG_LOGGING", false);
  }
}

}  // namespace

OutputFormat parseOutputFormat(const std::string& fmt) {
  std::string f = text_utils::toLowerAscii(text_utils::trim(fmt));
  if (f == "ttml") return OutputFormat::Ttml;
  if (f == "lrc") return OutputFormat::Lrc;
  if (f == "elrc") return OutputFormat::Elrc;
  if (f == "txt" || f == "plain" || f == "unsynced") return OutputFormat::Txt;
  if (f == "json") return OutputFormat::Json;
  if (f == "yaml" || f == "lyricsfile") return OutputFormat::Yaml;
  return OutputFormat::Any;
}

std::string outputFormatToString(OutputFormat fmt) {
  switch (fmt) {
    case OutputFormat::Any: return "any";
    case OutputFormat::Lrc: return "lrc";
    case OutputFormat::Elrc: return "elrc";
    case OutputFormat::Ttml: return "ttml";
    case OutputFormat::Txt: return "txt";
    case OutputFormat::Json: return "json";
    case OutputFormat::Yaml: return "yaml";
  }
  return "any";
}

std::string lyricModeToString(LyricMode mode) {
  switch (mode) {
    case LyricMode::Auto: return "auto";
    case LyricMode::Karaoke: return "karaoke";
    case LyricMode::Synced: return "synced";
    case LyricMode::Unsynced: return "unsynced";
    case LyricMode::Genius: return "genius";
  }
  return "auto";
}

std::string LyricsApp::usageText(const char* prog_name) {
  std::ostringstream os;
  os << "Usage: " << (prog_name ? prog_name : "lyrics-pot") << " [OPTIONS]\n\n"
     << "C++ port of Spicetify lyrics-plus with live .env configuration.\n\n"
     << "Required (unless --watch or --show-config):\n"
     << "  -t, --title <TITLE>       Song title\n"
     << "  -a, --artist <ARTIST>     Artist name\n\n"
     << "Targeting & Format Options:\n"
     << "  -e, --enhanced[=bool]     Target word-by-word synced (karaoke) lyrics\n"
     << "  -f, --format=<FORMAT>     Target format: TTML, LRC, ELRC, TXT, JSON, YAML, or any (default: from .env / any)\n"
     << "      --fallback            Allow falling back to line-synced/unsynced if target mode is unavailable\n\n"
     << "Optional Metadata:\n"
     << "  -A, --album <ALBUM>       Album name (improves matching accuracy)\n"
     << "  -d, --duration <DUR>      Track duration (seconds e.g. 200.04, or ms e.g. 200040ms)\n"
     << "      --isrc <ISRC>         Track ISRC (direct lrc.red lookup)\n"
     << "      --uri <URI>           Spotify track URI or ID (spotify:track:...)\n\n"
     << "Runtime & Output Options:\n"
     << "  -p, --provider <LIST>     Override provider order (comma-separated: lrclib,lrcred,netease,spotify,genius,ttml,local)\n"
     << "      --delay <MS>          Timing offset in milliseconds\n"
     << "      --translate           Include translation lines when available (e.g. Netease tlyric)\n"
     << "      --env <PATH>          Explicit path to .env file\n"
     << "      --no-cache            Skip reading local cache\n"
     << "      --save-cache          Save fetched lyrics to LOCAL_CACHE_DIR\n"
     << "  -o, --output <FILE>       Write output to file instead of stdout\n"
     << "      --watch               Interactive stdin mode (reloads .env on the fly when modified)\n"
     << "      --show-config         Print active .env path and provider configuration\n"
     << "  -v, --verbose             Log provider requests and decisions to stderr\n"
     << "  -h, --help                Show this help message\n";
  return os.str();
}

CliParseResult LyricsApp::parseArgs(int argc, char* argv[]) {
  CliParseResult parsed;
  auto& opts = parsed.options;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];

    auto next_val = [&](const std::string& flag) -> std::optional<std::string> {
      size_t eq = arg.find('=');
      if (eq != std::string::npos) {
        return arg.substr(eq + 1);
      }
      if (i + 1 < argc) {
        return std::string(argv[++i]);
      }
      parsed.ok = false;
      parsed.error_message = "Missing value for option: " + flag;
      return std::nullopt;
    };

    std::string key = arg;
    std::optional<std::string> inline_val;
    if (arg.rfind("--", 0) == 0) {
      size_t eq = arg.find('=');
      if (eq != std::string::npos) {
        key = arg.substr(0, eq);
        inline_val = arg.substr(eq + 1);
      }
    }

    if (key == "-h" || key == "--help") {
      parsed.show_help = true;
      return parsed;
    } else if (key == "-t" || key == "--title") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.track.title = *v;
    } else if (key == "-a" || key == "--artist") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.track.artist = *v;
      if (!v->empty()) opts.track.artists.push_back(*v);
    } else if (key == "-A" || key == "--album") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.track.album = *v;
    } else if (key == "-d" || key == "--duration") {
      auto v = next_val(key);
      if (!v) return parsed;
      auto d = parseDurationArgMs(*v);
      if (!d || *d < 0) {
        parsed.ok = false;
        parsed.error_message = "Invalid duration: " + *v;
        return parsed;
      }
      opts.track.duration_ms = *d;
    } else if (key == "--isrc") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.track.isrc = *v;
    } else if (key == "--uri") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.track.uri = *v;
    } else if (key == "-e" || key == "--enhanced") {
      opts.enhanced = inline_val.has_value() ? parseBoolFlagValue(*inline_val, true) : true;
      opts.enhanced_overridden = true;
    } else if (key == "-f" || key == "--format") {
      auto v = next_val(key);
      if (!v) return parsed;
      if (!isValidFormatName(*v)) {
        parsed.ok = false;
        parsed.error_message = "Unsupported format '" + *v + "' (expected: TTML, LRC, ELRC, TXT, JSON, YAML, or any)";
        return parsed;
      }
      opts.format = parseOutputFormat(*v);
      opts.format_overridden = true;
    } else if (key == "--fallback") {
      opts.allow_fallback = inline_val.has_value() ? parseBoolFlagValue(*inline_val, true) : true;
    } else if (key == "-p" || key == "--provider") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.provider_override = *v;
    } else if (key == "--delay") {
      auto v = next_val(key);
      if (!v) return parsed;
      try {
        opts.delay_ms = std::stoll(*v);
        opts.delay_overridden = true;
      } catch (...) {
        parsed.ok = false;
        parsed.error_message = "Invalid delay value: " + *v;
        return parsed;
      }
    } else if (key == "--translate") {
      opts.translate = inline_val.has_value() ? parseBoolFlagValue(*inline_val, true) : true;
    } else if (key == "--env") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.env_path = *v;
    } else if (key == "--no-cache" || key == "--refresh") {
      opts.no_cache = true;
    } else if (key == "--save-cache") {
      opts.save_cache = true;
    } else if (key == "-o" || key == "--output") {
      auto v = next_val(key);
      if (!v) return parsed;
      opts.output_path = *v;
    } else if (key == "--watch" || key == "--interactive") {
      opts.watch = true;
    } else if (key == "--show-config") {
      opts.show_config = true;
    } else if (key == "-v" || key == "--verbose") {
      opts.verbose = true;
    } else {
      parsed.ok = false;
      parsed.error_message = "Unknown option: " + arg;
      return parsed;
    }
  }

  return parsed;
}

std::string LyricsApp::formatOutput(const LyricsResult& result,
                                    const QueryOptions& options,
                                    const EnvConfig& cfg) {
  const bool use_raw = cfg.getBool("USE_NATIVE_RAW_OUTPUT", false);
  const bool include_translation =
      options.translate ||
      (cfg.getBool("TRANSLATION_ENABLED", false) &&
       cfg.getString("TRANSLATION_SOURCE", "none") != "none");
  const int64_t delay_ms = options.delay_overridden ? options.delay_ms : cfg.getInt64("GLOBAL_DELAY_MS", 0);

  switch (options.format) {
    case OutputFormat::Ttml: {
      if (use_raw && delay_ms == 0 && !result.raw_ttml.empty()) {
        return result.raw_ttml;
      }
      if (result.hasTimed()) {
        return ttml_codec::serialize(result, options.track, cfg, options.enhanced, include_translation);
      }
      return lrc_codec::serializePlain(result, cfg, include_translation);
    }
    case OutputFormat::Lrc: {
      if (use_raw && delay_ms == 0 && !options.enhanced && !result.raw_lrc.empty()) {
        return result.raw_lrc;
      }
      return lrc_codec::serializeLrc(result, options.track, cfg, options.enhanced, include_translation);
    }
    case OutputFormat::Elrc: {
      return lrc_codec::serializeLrc(result, options.track, cfg, true, include_translation);
    }
    case OutputFormat::Txt: {
      return lrc_codec::serializePlain(result, cfg, include_translation);
    }
    case OutputFormat::Json: {
      return json_codec::serialize(result, options.track, 2) + "\n";
    }
    case OutputFormat::Yaml: {
      if (use_raw && delay_ms == 0 && !result.raw_lyricsfile.empty()) {
        return result.raw_lyricsfile;
      }
      return lyricsfile_codec::serializeYaml(result, options.track);
    }
    case OutputFormat::Any: {
      if (options.enhanced && result.hasKaraoke()) {
        return lrc_codec::serializeLrc(result, options.track, cfg, true, include_translation);
      }
      if (result.hasKaraoke()) {
        return lrc_codec::serializeLrc(result, options.track, cfg, true, include_translation);
      }
      if (result.hasSynced()) {
        return lrc_codec::serializeLrc(result, options.track, cfg, false, include_translation);
      }
      return lrc_codec::serializePlain(result, cfg, include_translation);
    }
  }
  return "";
}

int LyricsApp::run(int argc, char* argv[]) {
  CliParseResult parsed = parseArgs(argc, argv);
  if (parsed.show_help) {
    std::cout << usageText(argc > 0 ? argv[0] : "lyrics-pot");
    return 0;
  }
  if (!parsed.ok) {
    std::cerr << "Error: " << parsed.error_message << "\n\n"
              << usageText(argc > 0 ? argv[0] : "lyrics-pot");
    return 1;
  }

  EnvConfig cfg;
  cfg.load(parsed.options.env_path);

  QueryOptions opts = parsed.options;
  resolveEffectiveOptions(opts, cfg);

  if (opts.verbose) {
    std::cerr << "[env] Loaded: " << (cfg.fileFound() ? cfg.loadedPath() : "none (defaults)") << "\n";
  }

  if (opts.show_config) {
    printConfigSummary(cfg, std::cout);
    if (opts.track.title.empty() && !opts.watch) {
      return 0;
    }
  }

  HttpClient http;
  http.configure(cfg);
  ProviderEngine engine;

  if (opts.watch) {
    if (opts.verbose) {
      std::cerr << "[watch] Reading track queries from stdin (format: Title | Artist [| Album | DurationSec]).\n";
    }
    std::string line;
    while (std::getline(std::cin, line)) {
      line = text_utils::trim(line);
      if (line.empty()) continue;

      if (cfg.reloadIfChanged()) {
        http.configure(cfg);
        if (opts.verbose) {
          std::cerr << "[env] Reloaded modified .env on the fly: " << cfg.loadedPath() << "\n";
        }
      }

      QueryOptions line_opts = parsed.options;
      resolveEffectiveOptions(line_opts, cfg);

      std::vector<std::string> parts;
      std::istringstream iss(line);
      std::string seg;
      while (std::getline(iss, seg, '|')) {
        parts.push_back(text_utils::trim(seg));
      }
      if (!parts.empty()) line_opts.track.title = parts[0];
      if (parts.size() >= 2) {
        line_opts.track.artist = parts[1];
        line_opts.track.artists = {parts[1]};
      }
      if (parts.size() >= 3) line_opts.track.album = parts[2];
      if (parts.size() >= 4) {
        if (auto d = parseDurationArgMs(parts[3])) {
          line_opts.track.duration_ms = *d;
        }
      }

      LyricsResult result = engine.resolve(line_opts, cfg, http);
      if (!result.error.empty()) {
        std::cerr << "Error: " << result.error << "\n";
      } else {
        std::cout << formatOutput(result, line_opts, cfg) << std::flush;
      }
    }
    return 0;
  }

  if (opts.track.title.empty() && opts.track.uri.empty() && opts.track.isrc.empty()) {
    std::cerr << "Error: --title (or --uri / --isrc) is required.\n\n"
              << usageText(argc > 0 ? argv[0] : "lyrics-pot");
    return 1;
  }

  LyricsResult result = engine.resolve(opts, cfg, http);
  if (!result.error.empty() || !result.hasAny()) {
    std::cerr << "Error: " << (result.error.empty() ? "No lyrics found" : result.error) << "\n";
    return 2;
  }

  if (opts.verbose) {
    std::cerr << "[result] provider=" << result.provider
              << " karaoke=" << result.karaoke.size()
              << " synced=" << result.synced.size()
              << " unsynced=" << result.unsynced.size()
              << " genius=" << (result.hasGenius() ? "yes" : "no") << "\n";
  }

  std::string out_text = formatOutput(result, opts, cfg);
  if (!opts.output_path.empty()) {
    std::ofstream fout(opts.output_path);
    if (!fout.is_open()) {
      std::cerr << "Error: Failed to open output file: " << opts.output_path << "\n";
      return 3;
    }
    fout << out_text;
    if (!fout.good()) {
      std::cerr << "Error: Failed writing output file: " << opts.output_path << "\n";
      return 3;
    }
  } else {
    std::cout << out_text;
  }

  return 0;
}

}  // namespace lyrics_pot
