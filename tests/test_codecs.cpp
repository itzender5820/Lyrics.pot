#include "lyrics_pot/app.hpp"
#include "lyrics_pot/env_config.hpp"
#include "lyrics_pot/json_codec.hpp"
#include "lyrics_pot/lrc_codec.hpp"
#include "lyrics_pot/lyricsfile_codec.hpp"
#include "lyrics_pot/provider.hpp"
#include "lyrics_pot/providers/local_provider.hpp"
#include "lyrics_pot/text_utils.hpp"
#include "lyrics_pot/ttml_codec.hpp"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace lyrics_pot;

namespace {

void testEnvConfigAndHotReload() {
  fs::path tmp_dir = fs::temp_directory_path() / ("lyrics_pot_test_" + std::to_string(::getpid()));
  fs::create_directories(tmp_dir);
  fs::path env_file = tmp_dir / ".env";

  {
    std::ofstream out(env_file);
    out << "# comment\n"
        << "PROVIDERS_ORDER=lrcred,lrclib\n"
        << "DEFAULT_FORMAT=\"ttml\" # inline comment\n"
        << "DEFAULT_ENHANCED=true\n"
        << "LRCLIB_BASE_URL='https://example.org'\n"
        << "EXPANDED=${LRCLIB_BASE_URL}/api\n";
  }

  EnvConfig cfg;
  assert(cfg.load(env_file.string()));
  assert(cfg.fileFound());
  auto order = cfg.getList("PROVIDERS_ORDER");
  assert(order.size() == 2 && order[0] == "lrcred" && order[1] == "lrclib");
  assert(cfg.getString("DEFAULT_FORMAT") == "ttml");
  assert(cfg.getBool("DEFAULT_ENHANCED") == true);
  assert(cfg.getString("LRCLIB_BASE_URL") == "https://example.org");
  assert(cfg.getString("EXPANDED") == "https://example.org/api");

  // Modify .env and verify on-the-fly reloadIfChanged()
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  {
    std::ofstream out(env_file);
    out << "PROVIDERS_ORDER=netease,lrclib\n"
        << "DEFAULT_FORMAT=lrc\n"
        << "DEFAULT_ENHANCED=false\n";
  }

  assert(cfg.reloadIfChanged());
  assert(cfg.getString("DEFAULT_FORMAT") == "lrc");
  assert(cfg.getBool("DEFAULT_ENHANCED") == false);
  auto order2 = cfg.getList("PROVIDERS_ORDER");
  assert(order2.size() == 2 && order2[0] == "netease" && order2[1] == "lrclib");

  fs::remove_all(tmp_dir);
}

void testTextUtils() {
  assert(text_utils::removeSongFeat("Blinding Lights (feat. Chromatics)") == "Blinding Lights");
  assert(text_utils::removeSongFeat("Song - feat. Artist") == "Song");
  assert(text_utils::removeExtraInfo("Title - Remastered 2020") == "Title");
  assert(text_utils::normalizeTitleForMatch("Blinding Lights (feat. Major Lazer) [Remix]") ==
         "blinding lights remix");
  assert(text_utils::containsHanCharacter("声生不息"));
  assert(!text_utils::containsHanCharacter("Blinding Lights"));
  assert(text_utils::isValidIsrc("USUG11904206"));
  assert(!text_utils::isValidIsrc("INVALID"));
  assert(text_utils::extractSpotifyTrackId("spotify:track:0VjIjW4GlUZAMYd2vXMi3b") == "0VjIjW4GlUZAMYd2vXMi3b");
  assert(text_utils::formatTimeLrc(59996, 2) == "01:00.00");
  assert(text_utils::formatTimeTtml(27395) == "00:27.395");
  assert(text_utils::formatTimeTtml(3661005) == "01:01:01.005");
  assert(text_utils::parseTtmlTimestampMs("00:27.395") == 27395);
  assert(text_utils::parseTtmlTimestampMs("27.5s") == 27500);
}

void testLyricsfileYamlAndRoundTrip() {
  const std::string yaml = R"(version: '1.0'
metadata:
  title: "Blinding Lights"
  artist: "The Weeknd"
  album: "After Hours"
  duration_ms: 200040
  language: "en"
lines:
  - text: "I been tryna call"
    start_ms: 27395
    end_ms: 28960
    performer: "The Weeknd"
    words:
      - text: "I "
        start_ms: 27395
        end_ms: 27549
      - text: "been "
        start_ms: 27549
        end_ms: 27740
      - text: "tryna "
        start_ms: 27740
        end_ms: 28077
      - text: "call"
        start_ms: 28077
        end_ms: 28960
)";

  LyricsResult res = lyricsfile_codec::parseYaml(yaml, 200040);
  assert(res.error.empty());
  assert(res.hasKaraoke());
  assert(res.karaoke.size() == 1);
  assert(res.karaoke[0].performer == "The Weeknd");
  assert(res.karaoke[0].words.size() == 4);
  assert(res.karaoke[0].words[0].word == "I ");
  assert(res.karaoke[0].words[0].start_ms == 27395);
  assert(res.karaoke[0].words[0].end_ms == 27549);

  EnvConfig cfg;
  TrackInfo track;
  track.title = "Blinding Lights";
  track.artist = "The Weeknd";
  track.duration_ms = 200040;

  // Serialize to TTML and parse back
  std::string ttml = ttml_codec::serialize(res, track, cfg, true);
  assert(ttml.find("itunes:timing=\"Word\"") != std::string::npos);
  assert(ttml.find("<span begin=\"00:27.395\" end=\"00:27.549\">I</span>") != std::string::npos);
  assert(ttml.find("The Weeknd") != std::string::npos);

  auto parsed_ttml = ttml_codec::parse(ttml, 200040);
  assert(parsed_ttml.timing_mode == "Word");
  assert(parsed_ttml.karaoke.size() == 1);
  assert(parsed_ttml.karaoke[0].words.size() == 4);
  assert(parsed_ttml.karaoke[0].performer == "The Weeknd");
  assert(parsed_ttml.karaoke[0].text == "I been tryna call");

  // Serialize to Enhanced LRC (prefix) and parse back
  std::string elrc = lrc_codec::serializeLrc(res, track, cfg, true);
  assert(elrc.find("[00:27.40]<00:27.40>I <00:27.55>been ") != std::string::npos);
  auto parsed_elrc = lrc_codec::parse(elrc, 200040);
  assert(parsed_elrc.karaoke.size() == 1);
  assert(parsed_elrc.karaoke[0].words.size() == 4);
  assert(parsed_elrc.karaoke[0].text == "I been tryna call");

  // Parse lyrics-plus suffix eLRC style too
  const std::string suffix_elrc = "[00:27.39]I <00:27.55>been <00:27.74>tryna <00:28.08>call<00:28.96>\n";
  auto parsed_suffix = lrc_codec::parse(suffix_elrc, 200040);
  assert(parsed_suffix.karaoke.size() == 1);
  assert(parsed_suffix.karaoke[0].words.size() == 4);
  assert(parsed_suffix.karaoke[0].words[0].start_ms == 27390);
  assert(parsed_suffix.karaoke[0].words[0].end_ms == 27550);

  // JSON round-trip
  std::string json_str = json_codec::serialize(res, track);
  LyricsResult from_json = json_codec::deserialize(json_str);
  assert(from_json.error.empty());
  assert(from_json.karaoke.size() == 1);
  assert(from_json.karaoke[0].words.size() == 4);
}

void testCliParsingAndLocalEngine() {
  char arg0[] = "lyrics-pot";
  char arg1[] = "--title";
  char arg2[] = "Blinding Lights";
  char arg3[] = "--artist=The Weeknd";
  char arg4[] = "--format=TTML";
  char arg5[] = "--enhanced";
  char* argv[] = {arg0, arg1, arg2, arg3, arg4, arg5};

  CliParseResult parsed = LyricsApp::parseArgs(6, argv);
  assert(parsed.ok);
  assert(!parsed.show_help);
  assert(parsed.options.track.title == "Blinding Lights");
  assert(parsed.options.track.artist == "The Weeknd");
  assert(parsed.options.format == OutputFormat::Ttml);
  assert(parsed.options.format_overridden);
  assert(parsed.options.enhanced);
  assert(parsed.options.enhanced_overridden);

  // Test engine targeting with local cache: line-only track MUST fail --enhanced unless --fallback
  fs::path tmp_cache = fs::temp_directory_path() / ("lyrics_pot_cache_" + std::to_string(::getpid()));
  fs::create_directories(tmp_cache);
  {
    std::ofstream lrc_out(tmp_cache / "Test Artist - Line Only.lrc");
    lrc_out << "[00:01.00]Line one\n[00:04.00]Line two\n";
  }

  EnvConfig cfg;
  cfg.loadFromString(
      "PROVIDERS_ORDER=local\n"
      "PROVIDER_LOCAL_ENABLED=true\n"
      "LOCAL_CACHE_DIR=" + tmp_cache.string() + "\n");

  HttpClient http;
  http.configure(cfg);
  ProviderEngine engine;

  QueryOptions q;
  q.track.title = "Line Only";
  q.track.artist = "Test Artist";
  q.format = OutputFormat::Ttml;
  q.format_overridden = true;
  q.enhanced = true;
  q.enhanced_overridden = true;

  LyricsResult strict_res = engine.resolve(q, cfg, http);
  assert(!strict_res.error.empty());  // Strict --enhanced rejects line-only lyrics

  q.enhanced = false;
  LyricsResult ttml_line_res = engine.resolve(q, cfg, http);
  assert(ttml_line_res.error.empty());
  assert(ttml_line_res.hasSynced());
  std::string out_ttml = LyricsApp::formatOutput(ttml_line_res, q, cfg);
  assert(out_ttml.find("itunes:timing=\"Line\"") != std::string::npos);
  assert(out_ttml.find("<p begin=\"00:01.000\" end=\"00:04.000\"") != std::string::npos);

  fs::remove_all(tmp_cache);
}

}  // namespace

int main() {
  testEnvConfigAndHotReload();
  testTextUtils();
  testLyricsfileYamlAndRoundTrip();
  testCliParsingAndLocalEngine();
  std::cout << "All lyrics-pot unit tests passed!\n";
  return 0;
}
