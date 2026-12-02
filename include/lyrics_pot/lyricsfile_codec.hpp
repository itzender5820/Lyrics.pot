#pragma once

#include "lyrics_pot/types.hpp"

#include <string>

namespace lyrics_pot {

namespace lyricsfile_codec {

/**
 * Parses Lyricsfile v1.0 YAML (direct port of lyrics-plus Lyricsfile.js).
 */
LyricsResult parseYaml(const std::string& yaml_text, int64_t fallback_duration_ms = 0);

/**
 * Serializes a LyricsResult into Lyricsfile v1.0 YAML.
 */
std::string serializeYaml(const LyricsResult& result, const TrackInfo& track);

}  // namespace lyricsfile_codec

}  // namespace lyrics_pot
