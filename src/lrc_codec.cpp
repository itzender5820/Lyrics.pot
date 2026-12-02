#include "lyrics_pot/lrc_codec.hpp"

#include "lyrics_pot/env_config.hpp"
#include "lyrics_pot/text_utils.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace lyrics_pot::lrc_codec {

namespace {

struct WordTag {
  size_t pos = 0;
  size_t len = 0;
  int64_t time_ms = 0;
};

bool isTimestampStr(const std::string& inner) {
  if (inner.empty()) return false;
  bool has_colon = false;
  for (unsigned char c : inner) {
    if (c == ':') {
      has_colon = true;
    } else if (!std::isdigit(c) && c != '.') {
      return false;
    }
  }
  return has_colon;
}

std::vector<WordTag> findAngleTags(const std::string& text) {
  std::vector<WordTag> tags;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t open = text.find('<', pos);
    if (open == std::string::npos) break;
    size_t close = text.find('>', open + 1);
    if (close == std::string::npos) break;
    std::string inner = text.substr(open + 1, close - open - 1);
    if (isTimestampStr(inner)) {
      if (auto ms = text_utils::parseLrcTimestampMs(inner)) {
        tags.push_back({open, close - open + 1, *ms});
        pos = close + 1;
        continue;
      }
    }
    pos = open + 1;
  }
  return tags;
}

std::string stripAngleTags(const std::string& text, const std::vector<WordTag>& tags) {
  if (tags.empty()) return text;
  std::string out;
  size_t cursor = 0;
  for (const auto& t : tags) {
    if (t.pos > cursor) {
      out.append(text, cursor, t.pos - cursor);
    }
    cursor = t.pos + t.len;
  }
  if (cursor < text.size()) {
    out.append(text, cursor, text.size() - cursor);
  }
  return out;
}

std::vector<LyricWord> parseKaraokeContent(const std::string& raw_content,
                                           int64_t line_start_ms,
                                           int64_t next_line_start_ms) {
  std::string content = text_utils::trim(raw_content);
  auto tags = findAngleTags(content);
  if (tags.empty()) {
    return {};
  }

  std::vector<LyricWord> words;
  // Determine if prefix (<t0>word1 <t1>word2...) or suffix (word1 <t1>word2 <t2>)
  bool is_prefix = (tags.front().pos == 0);
  if (!is_prefix) {
    // Also check if only whitespace precedes first tag
    if (text_utils::trim(content.substr(0, tags.front().pos)).empty()) {
      is_prefix = true;
    }
  }

  if (is_prefix) {
    for (size_t i = 0; i < tags.size(); ++i) {
      size_t text_start = tags[i].pos + tags[i].len;
      size_t text_end = (i + 1 < tags.size()) ? tags[i + 1].pos : content.size();
      std::string piece = content.substr(text_start, text_end - text_start);
      if (piece.empty()) {
        // Trailing end tag (e.g. <00:28.96> at end of line) sets previous word's end_ms.
        if (!words.empty()) {
          words.back().end_ms = std::max(words.back().start_ms, tags[i].time_ms);
          words.back().duration_ms = words.back().end_ms - words.back().start_ms;
        }
        continue;
      }
      int64_t w_start = tags[i].time_ms;
      int64_t w_end = (i + 1 < tags.size()) ? tags[i + 1].time_ms : next_line_start_ms;
      if (w_end < w_start) w_end = w_start;
      words.push_back({piece, w_start, w_end, w_end - w_start, false});
    }
  } else {
    size_t cursor = 0;
    int64_t prev_ms = line_start_ms;
    for (size_t i = 0; i < tags.size(); ++i) {
      std::string piece = content.substr(cursor, tags[i].pos - cursor);
      cursor = tags[i].pos + tags[i].len;
      if (!piece.empty()) {
        int64_t w_end = std::max(prev_ms, tags[i].time_ms);
        words.push_back({piece, prev_ms, w_end, w_end - prev_ms, false});
      }
      prev_ms = tags[i].time_ms;
    }
    if (cursor < content.size()) {
      std::string tail = content.substr(cursor);
      if (!text_utils::trim(tail).empty()) {
        int64_t w_end = std::max(prev_ms, next_line_start_ms);
        words.push_back({tail, prev_ms, w_end, w_end - prev_ms, false});
      }
    }
  }

  return words;
}

std::string buildEnhancedLineText(const LyricLine& line, int digits, const std::string& style) {
  if (line.words.empty()) {
    return line.text;
  }
  std::ostringstream oss;
  if (style == "suffix") {
    int64_t cursor_ms = line.start_ms;
    for (const auto& w : line.words) {
      int64_t end_ms = (w.end_ms > 0 || w.start_ms > 0) ? w.end_ms : cursor_ms + w.duration_ms;
      if (end_ms < cursor_ms) end_ms = cursor_ms;
      cursor_ms = end_ms;
      oss << w.word << "<" << text_utils::formatTimeLrc(end_ms, digits) << ">";
    }
  } else {
    int64_t last_end = line.start_ms;
    for (size_t i = 0; i < line.words.size(); ++i) {
      const auto& w = line.words[i];
      int64_t start_ms = (w.start_ms > 0 || i == 0) ? w.start_ms : last_end;
      int64_t end_ms = (w.end_ms >= start_ms && (w.end_ms > 0 || w.duration_ms == 0))
                           ? w.end_ms
                           : start_ms + std::max<int64_t>(0, w.duration_ms);
      oss << "<" << text_utils::formatTimeLrc(start_ms, digits) << ">" << w.word;
      last_end = end_ms;
    }
    if (line.end_ms.has_value() && *line.end_ms >= last_end) {
      last_end = *line.end_ms;
    }
    if (last_end > line.start_ms) {
      oss << "<" << text_utils::formatTimeLrc(last_end, digits) << ">";
    }
  }
  return oss.str();
}

}  // namespace

ParsedLrc parse(const std::string& lrc_text, int64_t fallback_duration_ms) {
  ParsedLrc parsed;
  std::istringstream stream(lrc_text);
  std::string raw_line;

  struct RawTimedEntry {
    int64_t start_ms = 0;
    std::string content;
  };
  std::vector<RawTimedEntry> timed_entries;
  bool any_karaoke = false;

  while (std::getline(stream, raw_line)) {
    if (!raw_line.empty() && raw_line.back() == '\r') {
      raw_line.pop_back();
    }
    std::string line = text_utils::trim(raw_line);
    if (line.empty()) continue;

    // Extract leading [ ... ] tags
    std::vector<int64_t> line_timestamps;
    size_t cursor = 0;
    bool metadata_tag = false;
    while (cursor < line.size() && line[cursor] == '[') {
      size_t close = line.find(']', cursor + 1);
      if (close == std::string::npos) break;
      std::string inner = line.substr(cursor + 1, close - cursor - 1);
      if (isTimestampStr(inner)) {
        if (auto ms = text_utils::parseLrcTimestampMs(inner)) {
          line_timestamps.push_back(*ms);
        }
        cursor = close + 1;
        while (cursor < line.size() && line[cursor] == ' ') {
          // Only skip spaces between consecutive timestamps, keep leading spaces if no more '['
          if (cursor + 1 < line.size() && line[cursor + 1] == '[') {
            ++cursor;
          } else {
            break;
          }
        }
      } else {
        // Metadata tag like [ti:Title], [ar:Artist], [al:Album], [length:03:20]
        size_t colon = inner.find(':');
        if (colon != std::string::npos && cursor == 0 && close == line.size() - 1) {
          std::string tag = text_utils::toLowerAscii(text_utils::trim(inner.substr(0, colon)));
          std::string val = text_utils::trim(inner.substr(colon + 1));
          if (tag == "ti") parsed.title = val;
          else if (tag == "ar") parsed.artist = val;
          else if (tag == "al") parsed.album = val;
          else if (tag == "length") {
            if (auto d = text_utils::parseLrcTimestampMs(val)) {
              parsed.duration_ms = *d;
            }
          }
          metadata_tag = true;
        }
        break;
      }
    }

    if (metadata_tag) continue;

    std::string content = text_utils::trim(line.substr(cursor));
    if (line_timestamps.empty()) {
      // Unsynced line
      if (!content.empty()) {
        LyricLine ul;
        ul.text = content;
        parsed.unsynced.push_back(std::move(ul));
      }
    } else {
      for (int64_t ts : line_timestamps) {
        timed_entries.push_back({ts, content});
      }
    }
  }

  if (!timed_entries.empty()) {
    std::stable_sort(timed_entries.begin(), timed_entries.end(),
                     [](const RawTimedEntry& a, const RawTimedEntry& b) {
                       return a.start_ms < b.start_ms;
                     });

    for (size_t i = 0; i < timed_entries.size(); ++i) {
      const auto& entry = timed_entries[i];
      int64_t next_start = (i + 1 < timed_entries.size())
                               ? timed_entries[i + 1].start_ms
                               : (fallback_duration_ms > entry.start_ms ? fallback_duration_ms
                                                                        : entry.start_ms + 3000);

      auto angle_tags = findAngleTags(entry.content);
      std::string plain_text = text_utils::trim(stripAngleTags(entry.content, angle_tags));
      if (plain_text.empty()) {
        plain_text = "♪";
      }

      LyricLine s_line;
      s_line.start_ms = entry.start_ms;
      s_line.text = plain_text;

      if (!angle_tags.empty()) {
        auto words = parseKaraokeContent(entry.content, entry.start_ms, next_start);
        if (!words.empty()) {
          any_karaoke = true;
          LyricLine k_line;
          k_line.start_ms = entry.start_ms;
          k_line.end_ms = words.back().end_ms;
          k_line.text = plain_text;
          k_line.words = std::move(words);
          parsed.karaoke.push_back(std::move(k_line));
          s_line.end_ms = parsed.karaoke.back().end_ms;
        }
      }

      parsed.synced.push_back(s_line);
      LyricLine u_line;
      u_line.text = plain_text;
      parsed.unsynced.push_back(std::move(u_line));
    }

    if (!any_karaoke) {
      parsed.karaoke.clear();
    }
  }

  return parsed;
}

std::string serializeLrc(const LyricsResult& result,
                         const TrackInfo& track,
                         const EnvConfig& cfg,
                         bool enhanced,
                         bool include_translation) {
  const int digits = cfg.getInt("LRC_MS_DIGITS", 2);
  const bool include_meta = cfg.getBool("LRC_INCLUDE_METADATA_TAGS", true);
  const std::string elrc_style = text_utils::toLowerAscii(cfg.getString("ELRC_TAG_STYLE", "prefix"));
  const std::string trans_mode = text_utils::toLowerAscii(cfg.getString("TRANSLATION_DISPLAY_MODE", "replace"));

  const std::vector<LyricLine>* lines = nullptr;
  if (enhanced && result.hasKaraoke()) {
    lines = &result.karaoke;
  } else if (result.hasSynced()) {
    lines = &result.synced;
  } else if (result.hasKaraoke()) {
    lines = &result.karaoke;
  }

  if (!lines || lines->empty()) {
    return serializePlain(result, cfg, include_translation);
  }

  std::ostringstream out;
  if (include_meta) {
    const std::string& ti = !result.resolved_title.empty() ? result.resolved_title : track.title;
    const std::string& ar = !result.resolved_artist.empty() ? result.resolved_artist : track.artist;
    const std::string& al = !result.resolved_album.empty() ? result.resolved_album : track.album;
    const int64_t dur = result.resolved_duration_ms > 0 ? result.resolved_duration_ms : track.duration_ms;

    if (!ti.empty()) out << "[ti:" << ti << "]\n";
    if (!ar.empty()) out << "[ar:" << ar << "]\n";
    if (!al.empty()) out << "[al:" << al << "]\n";
    if (dur > 0) out << "[length:" << text_utils::formatTimeLrc(dur, digits) << "]\n";
  }

  for (const auto& line : *lines) {
    std::string ts = "[" + text_utils::formatTimeLrc(line.start_ms, digits) + "]";
    std::string body;
    if (enhanced && !line.words.empty()) {
      body = buildEnhancedLineText(line, digits, elrc_style);
    } else {
      body = line.text;
    }

    if (include_translation && !line.translation_text.empty() && line.translation_text != line.text) {
      if (trans_mode == "replace") {
        out << ts << line.translation_text << "\n";
      } else {
        out << ts << body << "\n";
        out << ts << line.translation_text << "\n";
      }
    } else {
      out << ts << body << "\n";
    }
  }
  return out.str();
}

std::string serializePlain(const LyricsResult& result,
                           const EnvConfig& cfg,
                           bool include_translation) {
  const std::string trans_mode = text_utils::toLowerAscii(cfg.getString("TRANSLATION_DISPLAY_MODE", "replace"));
  std::ostringstream out;

  const std::vector<LyricLine>* lines = nullptr;
  if (result.hasUnsynced()) {
    lines = &result.unsynced;
  } else if (result.hasSynced()) {
    lines = &result.synced;
  } else if (result.hasKaraoke()) {
    lines = &result.karaoke;
  }

  if (lines && !lines->empty()) {
    for (const auto& line : *lines) {
      if (include_translation && !line.translation_text.empty() && line.translation_text != line.text) {
        if (trans_mode == "replace") {
          out << line.translation_text << "\n";
        } else {
          out << line.text << "\n" << line.translation_text << "\n";
        }
      } else {
        out << line.text << "\n";
      }
    }
    return out.str();
  }

  if (!result.genius_text.empty()) {
    out << result.genius_text;
    if (result.genius_text.back() != '\n') out << "\n";
    return out.str();
  }
  return "";
}

}  // namespace lyrics_pot::lrc_codec
