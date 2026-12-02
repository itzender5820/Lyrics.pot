#pragma once

#include "lyrics_pot/types.hpp"

#include <string>

namespace lyrics_pot {

namespace json_codec {

std::string serialize(const LyricsResult& result, const TrackInfo& track, int indent = 2);
LyricsResult deserialize(const std::string& json_str);

}  // namespace json_codec

}  // namespace lyrics_pot
