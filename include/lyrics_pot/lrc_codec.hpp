#pragma once

#include "lyrics_pot/types.hpp"

#include <string>

namespace lyrics_pot {

class EnvConfig;

namespace lrc_codec {

struct ParsedLrc {
  std::vector<LyricLine> karaoke;
  std::vector<LyricLine> synced;
  std::vector<LyricLine> unsynced;
  std::string title;
  std::string artist;
  std::string album;
  int64_t duration_ms = 0;
};

ParsedLrc parse(const std::string& lrc_text, int64_t fallback_duration_ms = 0);

std::string serializeLrc(const LyricsResult& result,
                         const TrackInfo& track,
                         const EnvConfig& cfg,
                         bool enhanced,
                         bool include_translation = false);

std::string serializePlain(const LyricsResult& result,
                           const EnvConfig& cfg,
                           bool include_translation = false);

}  // namespace lrc_codec

}  // namespace lyrics_pot
