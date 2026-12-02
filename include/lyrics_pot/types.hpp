#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lyrics_pot {

/**
 * Lyric synchronization modes matching lyrics-plus modes (KARAOKE, SYNCED, UNSYNCED, GENIUS).
 */
enum class LyricMode {
  Auto = -1,
  Karaoke = 0,   // Word-by-word synced
  Synced = 1,    // Line-by-line synced
  Unsynced = 2,  // Plain text lines
  Genius = 3,    // Genius HTML/text lyrics
};

/**
 * Target output/search format requested by CLI or .env.
 */
enum class OutputFormat {
  Any,
  Lrc,
  Elrc,
  Ttml,
  Txt,
  Json,
  Yaml,
};

struct TrackInfo {
  std::string title;
  std::string artist;
  std::vector<std::string> artists;
  std::string album;
  int64_t duration_ms = 0;
  std::string isrc;
  std::string uri;
};

struct LyricWord {
  std::string word;
  int64_t start_ms = 0;
  int64_t end_ms = 0;
  int64_t duration_ms = 0;
  bool is_background = false;
};

struct LyricLine {
  int64_t start_ms = 0;
  std::optional<int64_t> end_ms;
  std::string text;
  std::string original_text;
  std::string translation_text;
  std::string performer;
  std::vector<LyricWord> words;
};

struct GeniusVersion {
  std::string title;
  std::string url;
};

struct LyricsResult {
  std::string uri;
  std::string provider;
  std::string language;
  std::string copyright;
  std::string error;
  bool instrumental = false;

  std::vector<LyricLine> karaoke;
  std::vector<LyricLine> synced;
  std::vector<LyricLine> unsynced;
  std::vector<LyricLine> translation;
  std::string genius_html;
  std::string genius_text;
  std::vector<GeniusVersion> genius_versions;

  // Preserved raw payloads when source provides native formats.
  std::string raw_ttml;
  std::string raw_lrc;
  std::string raw_lyricsfile;

  // Resolved track metadata if enriched by provider.
  std::string resolved_title;
  std::string resolved_artist;
  std::string resolved_album;
  int64_t resolved_duration_ms = 0;
  std::string resolved_isrc;

  bool hasKaraoke() const { return !karaoke.empty(); }
  bool hasSynced() const { return !synced.empty(); }
  bool hasUnsynced() const { return !unsynced.empty(); }
  bool hasGenius() const { return !genius_text.empty() || !genius_html.empty(); }
  bool hasAny() const {
    return hasKaraoke() || hasSynced() || hasUnsynced() || hasGenius();
  }
  bool hasTimed() const { return hasKaraoke() || hasSynced(); }
};

struct QueryOptions {
  TrackInfo track;
  OutputFormat format = OutputFormat::Any;
  bool format_overridden = false;
  bool enhanced = false;
  bool enhanced_overridden = false;
  bool allow_fallback = false;
  bool translate = false;
  bool no_cache = false;
  bool save_cache = false;
  bool verbose = false;
  bool watch = false;
  bool show_config = false;
  int64_t delay_ms = 0;
  bool delay_overridden = false;
  std::string provider_override;
  std::string env_path;
  std::string output_path;
};

OutputFormat parseOutputFormat(const std::string& fmt);
std::string outputFormatToString(OutputFormat fmt);
std::string lyricModeToString(LyricMode mode);

}  // namespace lyrics_pot
