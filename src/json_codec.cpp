#include "lyrics_pot/json_codec.hpp"

#include <nlohmann/json.hpp>

namespace lyrics_pot::json_codec {

namespace {

nlohmann::json lineToJson(const LyricLine& line, bool include_words) {
  nlohmann::json j = {
      {"startTime", line.start_ms},
      {"text", line.text},
  };
  if (line.end_ms.has_value()) {
    j["endTime"] = *line.end_ms;
  }
  if (!line.performer.empty()) {
    j["performer"] = line.performer;
  }
  if (!line.original_text.empty()) {
    j["originalText"] = line.original_text;
  }
  if (!line.translation_text.empty()) {
    j["translationText"] = line.translation_text;
  }
  if (include_words && !line.words.empty()) {
    nlohmann::json words = nlohmann::json::array();
    for (const auto& w : line.words) {
      words.push_back({
          {"word", w.word},
          {"startTime", w.start_ms},
          {"endTime", w.end_ms},
          {"time", w.duration_ms},
          {"background", w.is_background},
      });
    }
    j["words"] = std::move(words);
  }
  return j;
}

LyricLine jsonToLine(const nlohmann::json& j) {
  LyricLine line;
  line.start_ms = j.value("startTime", int64_t{0});
  if (j.contains("endTime") && j["endTime"].is_number_integer()) {
    line.end_ms = j["endTime"].get<int64_t>();
  }
  line.text = j.value("text", "");
  line.performer = j.value("performer", "");
  line.original_text = j.value("originalText", "");
  line.translation_text = j.value("translationText", "");
  if (j.contains("words") && j["words"].is_array()) {
    for (const auto& wj : j["words"]) {
      LyricWord w;
      w.word = wj.value("word", "");
      w.start_ms = wj.value("startTime", int64_t{0});
      w.end_ms = wj.value("endTime", int64_t{0});
      w.duration_ms = wj.value("time", int64_t{0});
      w.is_background = wj.value("background", false);
      line.words.push_back(std::move(w));
    }
  }
  return line;
}

}  // namespace

std::string serialize(const LyricsResult& result, const TrackInfo& track, int indent) {
  nlohmann::json j;
  j["provider"] = result.provider;
  j["uri"] = !result.uri.empty() ? result.uri : track.uri;
  j["title"] = !result.resolved_title.empty() ? result.resolved_title : track.title;
  j["artist"] = !result.resolved_artist.empty() ? result.resolved_artist : track.artist;
  j["album"] = !result.resolved_album.empty() ? result.resolved_album : track.album;
  j["durationMs"] = result.resolved_duration_ms > 0 ? result.resolved_duration_ms : track.duration_ms;
  j["isrc"] = !result.resolved_isrc.empty() ? result.resolved_isrc : track.isrc;
  j["language"] = result.language;
  j["instrumental"] = result.instrumental;
  if (!result.copyright.empty()) {
    j["copyright"] = result.copyright;
  }

  if (result.hasKaraoke()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& l : result.karaoke) arr.push_back(lineToJson(l, true));
    j["karaoke"] = std::move(arr);
  } else {
    j["karaoke"] = nullptr;
  }

  if (result.hasSynced()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& l : result.synced) arr.push_back(lineToJson(l, false));
    j["synced"] = std::move(arr);
  } else {
    j["synced"] = nullptr;
  }

  if (result.hasUnsynced()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& l : result.unsynced) arr.push_back({{"text", l.text}});
    j["unsynced"] = std::move(arr);
  } else {
    j["unsynced"] = nullptr;
  }

  if (!result.translation.empty()) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& l : result.translation) arr.push_back(lineToJson(l, false));
    j["translation"] = std::move(arr);
  } else {
    j["translation"] = nullptr;
  }

  if (result.hasGenius()) {
    j["genius"] = result.genius_text;
  } else {
    j["genius"] = nullptr;
  }

  return j.dump(indent);
}

LyricsResult deserialize(const std::string& json_str) {
  LyricsResult res;
  try {
    auto j = nlohmann::json::parse(json_str);
    res.provider = j.value("provider", "");
    res.uri = j.value("uri", "");
    res.resolved_title = j.value("title", "");
    res.resolved_artist = j.value("artist", "");
    res.resolved_album = j.value("album", "");
    res.resolved_duration_ms = j.value("durationMs", int64_t{0});
    res.resolved_isrc = j.value("isrc", "");
    res.language = j.value("language", "");
    res.instrumental = j.value("instrumental", false);
    res.copyright = j.value("copyright", "");

    if (j.contains("karaoke") && j["karaoke"].is_array()) {
      for (const auto& item : j["karaoke"]) res.karaoke.push_back(jsonToLine(item));
    }
    if (j.contains("synced") && j["synced"].is_array()) {
      for (const auto& item : j["synced"]) res.synced.push_back(jsonToLine(item));
    }
    if (j.contains("unsynced") && j["unsynced"].is_array()) {
      for (const auto& item : j["unsynced"]) res.unsynced.push_back(jsonToLine(item));
    }
    if (j.contains("translation") && j["translation"].is_array()) {
      for (const auto& item : j["translation"]) res.translation.push_back(jsonToLine(item));
    }
    if (j.contains("genius") && j["genius"].is_string()) {
      res.genius_text = j["genius"].get<std::string>();
    }
  } catch (const std::exception& ex) {
    res.error = ex.what();
  }
  return res;
}

}  // namespace lyrics_pot::json_codec
