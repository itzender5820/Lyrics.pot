#pragma once

#include "lyrics_pot/types.hpp"

#include <string>

namespace lyrics_pot {

class EnvConfig;

namespace ttml_codec {

struct ParsedTtml {
  std::vector<LyricLine> karaoke;
  std::vector<LyricLine> synced;
  std::vector<LyricLine> unsynced;
  std::string language;
  std::string timing_mode;  // "Word", "Line", "None", etc.
};

ParsedTtml parse(const std::string& ttml_xml, int64_t fallback_duration_ms = 0);

std::string serialize(const LyricsResult& result,
                      const TrackInfo& track,
                      const EnvConfig& cfg,
                      bool prefer_enhanced,
                      bool include_translation = false);

}  // namespace ttml_codec

}  // namespace lyrics_pot
