#include "lyrics_pot/provider.hpp"

#include "lyrics_pot/providers/genius_provider.hpp"
#include "lyrics_pot/providers/local_provider.hpp"
#include "lyrics_pot/providers/lrclib_provider.hpp"
#include "lyrics_pot/providers/lrcred_provider.hpp"
#include "lyrics_pot/providers/netease_provider.hpp"
#include "lyrics_pot/providers/spotify_provider.hpp"
#include "lyrics_pot/providers/ttml_provider.hpp"
#include "lyrics_pot/text_utils.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>

namespace lyrics_pot {

namespace {

bool supportsMode(const ILyricsProvider* provider, LyricMode mode) {
  if (mode == LyricMode::Auto) return true;
  for (LyricMode m : provider->supportedModes()) {
    if (m == mode) return true;
  }
  return false;
}

void mergeResult(LyricsResult& dst, const LyricsResult& src, const std::string& target_mode_label) {
  if (dst.uri.empty()) dst.uri = src.uri;
  if (dst.language.empty()) dst.language = src.language;
  if (dst.resolved_title.empty()) dst.resolved_title = src.resolved_title;
  if (dst.resolved_artist.empty()) dst.resolved_artist = src.resolved_artist;
  if (dst.resolved_album.empty()) dst.resolved_album = src.resolved_album;
  if (dst.resolved_duration_ms == 0) dst.resolved_duration_ms = src.resolved_duration_ms;
  if (dst.resolved_isrc.empty()) dst.resolved_isrc = src.resolved_isrc;
  if (!dst.instrumental) dst.instrumental = src.instrumental;

  if (dst.karaoke.empty() && !src.karaoke.empty()) dst.karaoke = src.karaoke;
  if (dst.synced.empty() && !src.synced.empty()) dst.synced = src.synced;
  if (dst.unsynced.empty() && !src.unsynced.empty()) dst.unsynced = src.unsynced;
  if (dst.translation.empty() && !src.translation.empty()) dst.translation = src.translation;
  if (dst.genius_text.empty() && !src.genius_text.empty()) dst.genius_text = src.genius_text;
  if (dst.genius_html.empty() && !src.genius_html.empty()) dst.genius_html = src.genius_html;
  if (dst.genius_versions.empty() && !src.genius_versions.empty()) dst.genius_versions = src.genius_versions;
  if (dst.raw_ttml.empty() && !src.raw_ttml.empty()) dst.raw_ttml = src.raw_ttml;
  if (dst.raw_lrc.empty() && !src.raw_lrc.empty()) dst.raw_lrc = src.raw_lrc;
  if (dst.raw_lyricsfile.empty() && !src.raw_lyricsfile.empty()) dst.raw_lyricsfile = src.raw_lyricsfile;

  if (dst.provider.empty()) {
    dst.provider = src.provider;
  } else if (src.provider != "local" && dst.provider != src.provider && !target_mode_label.empty()) {
    std::string note = target_mode_label + " lyrics provided by " + src.provider;
    if (dst.copyright.empty()) {
      dst.copyright = note;
    } else {
      dst.copyright = note + "\n" + dst.copyright;
    }
  }
}

void shiftLineTimes(std::vector<LyricLine>& lines, int64_t delay_ms) {
  if (delay_ms == 0) return;
  for (auto& line : lines) {
    line.start_ms = std::max<int64_t>(0, line.start_ms + delay_ms);
    if (line.end_ms.has_value()) {
      line.end_ms = std::max<int64_t>(line.start_ms, *line.end_ms + delay_ms);
    }
    for (auto& w : line.words) {
      w.start_ms = std::max<int64_t>(0, w.start_ms + delay_ms);
      w.end_ms = std::max<int64_t>(w.start_ms, w.end_ms + delay_ms);
    }
  }
}

void applyDelay(LyricsResult& res, int64_t delay_ms) {
  if (delay_ms == 0) return;
  shiftLineTimes(res.karaoke, delay_ms);
  shiftLineTimes(res.synced, delay_ms);
  shiftLineTimes(res.translation, delay_ms);
}

}  // namespace

ProviderEngine::ProviderEngine() {
  providers_.push_back(std::make_unique<LocalProvider>());
  providers_.push_back(std::make_unique<TtmlProvider>());
  providers_.push_back(std::make_unique<LrclibProvider>());
  providers_.push_back(std::make_unique<LrcRedProvider>());
  providers_.push_back(std::make_unique<NeteaseProvider>());
  providers_.push_back(std::make_unique<SpotifyProvider>());
  providers_.push_back(std::make_unique<GeniusProvider>());
}

const ILyricsProvider* ProviderEngine::findProvider(const std::string& id) const {
  std::string lower_id = text_utils::toLowerAscii(text_utils::trim(id));
  for (const auto& p : providers_) {
    if (p->id() == lower_id) return p.get();
  }
  return nullptr;
}

LyricsResult ProviderEngine::resolve(const QueryOptions& options,
                                     const EnvConfig& cfg,
                                     const HttpClient& http) const {
  const bool want_enhanced = options.enhanced || cfg.getBool("DEFAULT_ENHANCED", false);
  const bool allow_fallback = options.allow_fallback || cfg.getBool("ALLOW_FALLBACK", false);
  const bool prefer_enhanced_ttml = cfg.getBool("PREFER_ENHANCED_FOR_TTML", false);
  const bool want_timed_only = (options.format == OutputFormat::Lrc ||
                                options.format == OutputFormat::Elrc ||
                                options.format == OutputFormat::Ttml);

  std::vector<std::string> order;
  if (!options.provider_override.empty()) {
    std::istringstream ss(options.provider_override);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
      std::string t = text_utils::toLowerAscii(text_utils::trim(tok));
      if (!t.empty()) order.push_back(t);
    }
  } else {
    order = cfg.getList("PROVIDERS_ORDER", "local,ttml,lrclib,lrcred,netease,spotify,genius");
  }

  // Ensure every known provider not explicitly listed is not invoked unless listed in PROVIDERS_ORDER
  LyricsResult final_data;
  final_data.uri = options.track.uri;
  bool satisfied = false;
  bool loaded_from_local = false;

  const LyricMode filter_mode = want_enhanced ? LyricMode::Karaoke
                              : (want_timed_only ? LyricMode::Synced : LyricMode::Auto);
  const std::string mode_label = want_enhanced ? "Karaoke" : (want_timed_only ? "Synced" : "");

  for (const auto& pid : order) {
    const ILyricsProvider* provider = findProvider(pid);
    if (!provider) continue;
    if (options.no_cache && provider->id() == "local") continue;

    // When --provider explicitly passed, allow querying even if disabled in .env
    if (options.provider_override.empty() && !provider->isEnabled(cfg)) {
      if (options.verbose) {
        std::cerr << "[engine] Skipping disabled provider: " << provider->id() << "\n";
      }
      continue;
    }

    if (!allow_fallback && !supportsMode(provider, filter_mode)) {
      if (options.verbose) {
        std::cerr << "[engine] Skipping " << provider->id()
                  << " (does not support target mode)\n";
      }
      continue;
    }

    if (options.verbose) {
      std::cerr << "[engine] Trying provider: " << provider->id() << "\n";
    }

    LyricsResult data = provider->fetch(options.track, cfg, http, want_enhanced, options.verbose);
    if (!data.error.empty() || !data.hasAny()) {
      if (options.verbose) {
        std::cerr << "[engine] Provider " << provider->id() << " yielded no usable lyrics"
                  << (data.error.empty() ? "" : (": " + data.error)) << "\n";
      }
      continue;
    }

    mergeResult(final_data, data, mode_label);

    if (want_enhanced) {
      if (data.hasKaraoke()) {
        satisfied = true;
        if (provider->id() == "local") loaded_from_local = true;
        break;
      }
      if (options.verbose) {
        std::cerr << "[engine] Provider " << provider->id()
                  << " had no word-by-word karaoke timing; continuing search\n";
      }
      continue;
    }

    if (want_timed_only) {
      if (options.format == OutputFormat::Ttml && prefer_enhanced_ttml) {
        if (data.hasKaraoke()) {
          satisfied = true;
          if (provider->id() == "local") loaded_from_local = true;
          break;
        }
        continue;
      }
      if (data.hasTimed()) {
        satisfied = true;
        if (provider->id() == "local") loaded_from_local = true;
        break;
      }
      if (options.verbose) {
        std::cerr << "[engine] Provider " << provider->id()
                  << " only had unsynced lyrics for timed format request; continuing\n";
      }
      continue;
    }

    // OutputFormat::Any / Txt / Json / Yaml without --enhanced: first hit wins (lyrics-plus mode === -1)
    satisfied = true;
    if (provider->id() == "local") loaded_from_local = true;
    break;
  }

  if (!satisfied) {
    if (options.format == OutputFormat::Ttml && prefer_enhanced_ttml && final_data.hasTimed()) {
      satisfied = true;
    } else if (allow_fallback && final_data.hasAny()) {
      satisfied = true;
    } else {
      if (want_enhanced) {
        final_data.error = "No word-by-word synced (enhanced) lyrics found";
        if (final_data.hasSynced()) {
          final_data.error += " (line-synced lyrics are available; retry without --enhanced or with --fallback)";
        } else if (final_data.hasUnsynced()) {
          final_data.error += " (unsynced lyrics are available; retry without --enhanced or with --fallback)";
        }
      } else if (want_timed_only) {
        final_data.error = "No timed lyrics found for target format " + outputFormatToString(options.format);
        if (final_data.hasUnsynced()) {
          final_data.error += " (unsynced lyrics are available; retry with --format=any or --fallback)";
        }
      } else if (!final_data.hasAny()) {
        final_data.error = "No lyrics found across enabled providers";
      }
      return final_data;
    }
  }

  const int64_t delay_ms = options.delay_overridden ? options.delay_ms : cfg.getInt64("GLOBAL_DELAY_MS", 0);
  applyDelay(final_data, delay_ms);

  if ((options.save_cache || cfg.getBool("AUTO_CACHE", false)) && !loaded_from_local && final_data.hasAny()) {
    LocalProvider::saveToCache(options.track, final_data, cfg);
  }

  return final_data;
}

}  // namespace lyrics_pot
