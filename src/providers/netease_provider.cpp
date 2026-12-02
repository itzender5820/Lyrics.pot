#include "lyrics_pot/providers/netease_provider.hpp"

#include "lyrics_pot/text_utils.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <regex>
#include <sstream>
#include <unordered_map>

namespace lyrics_pot {

namespace {

struct ParsedTsLine {
  std::string time;
  std::string text;
};

ParsedTsLine parseNeteaseTimestampLine(const std::string& line) {
  // Matches leading [tag] brackets and trailing text, mirroring ProviderNetease.parseTimestamp
  std::vector<std::string> tags;
  std::string text;
  size_t pos = 0;
  while (pos < line.size()) {
    if (line[pos] == '[') {
      size_t close = line.find(']', pos + 1);
      if (close != std::string::npos) {
        tags.push_back(line.substr(pos + 1, close - pos - 1));
        pos = close + 1;
        continue;
      }
    }
    size_t next_bracket = line.find('[', pos);
    if (next_bracket == std::string::npos) {
      text += line.substr(pos);
      break;
    }
    text += line.substr(pos, next_bracket - pos);
    pos = next_bracket;
  }

  if (tags.empty()) {
    return {"", line};
  }
  text = text_utils::capitalize(text_utils::normalize(text, false));
  return {tags.front(), text};
}

std::vector<LyricWord> breakdownKaraokeLine(const std::string& text, int64_t line_start_ms) {
  // Format: (0,508)Don't(0,1) (0,151)want(0,1) ... or (start,dur,0)word...
  static const std::regex kTagRe(R"(\((\d+),(\d+)(?:,\d+)?\))");
  std::vector<LyricWord> words;

  std::sregex_iterator it(text.begin(), text.end(), kTagRe);
  std::sregex_iterator end;
  std::vector<std::pair<size_t, std::pair<size_t, int64_t>>> matches;
  for (; it != end; ++it) {
    int64_t dur = 0;
    try {
      dur = std::stoll((*it)[2].str());
    } catch (...) {
      dur = 0;
    }
    matches.push_back({static_cast<size_t>(it->position()), {static_cast<size_t>(it->length()), dur}});
  }

  int64_t cursor_ms = line_start_ms;
  for (size_t i = 0; i < matches.size(); ++i) {
    size_t seg_start = matches[i].first + matches[i].second.first;
    size_t seg_end = (i + 1 < matches.size()) ? matches[i + 1].first : text.size();
    std::string piece = text.substr(seg_start, seg_end - seg_start);
    int64_t dur = std::max<int64_t>(0, matches[i].second.second);

    if (piece == " ") {
      if (!words.empty() && (words.back().word.empty() || words.back().word.back() != ' ')) {
        words.back().word += " ";
      }
      cursor_ms += dur;
      continue;
    }
    if (piece.empty()) {
      cursor_ms += dur;
      continue;
    }

    int64_t w_start = cursor_ms;
    int64_t w_end = w_start + dur;
    cursor_ms = w_end;
    words.push_back({piece + " ", w_start, w_end, dur, false});
  }

  if (!words.empty() && words.back().word.size() > 1 && words.back().word.back() == ' ') {
    // Keep clean line text without trailing artifact if single space was appended
  }
  return words;
}

bool containsCredit(const std::string& text, const std::string& credit_regex) {
  if (credit_regex.empty() || text.empty()) return false;
  return text_utils::regexTest(credit_regex, text, true);
}

std::string joinWordsText(const std::vector<LyricWord>& words) {
  std::string out;
  for (const auto& w : words) {
    out += w.word;
  }
  return text_utils::trim(out);
}

}  // namespace

bool NeteaseProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_NETEASE_ENABLED", true);
}

LyricsResult NeteaseProvider::fetch(const TrackInfo& track,
                                    const EnvConfig& cfg,
                                    const HttpClient& http,
                                    bool /*want_enhanced*/,
                                    bool verbose) const {
  LyricsResult res;
  res.uri = track.uri;
  res.provider = "Netease";

  const std::string base_url = cfg.getString("NETEASE_BASE_URL", "https://music.xianqiao.wang/neteaseapiv2");
  const std::string search_path = cfg.getString("NETEASE_SEARCH_PATH", "/search?limit=10&type=1&keywords=");
  const std::string lyric_path = cfg.getString("NETEASE_LYRIC_PATH", "/lyric?id=");
  const std::string ua = cfg.getString("NETEASE_USER_AGENT",
                                       "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:93.0) Gecko/20100101 Firefox/93.0");
  const std::string referer = cfg.getString("NETEASE_REFERER", "");
  const int64_t dur_tol_ms = cfg.getInt64("NETEASE_DURATION_TOLERANCE_MS", 3000);
  const std::string inst_text = cfg.getString("NETEASE_INSTRUMENTAL_TEXT", "纯音乐, 请欣赏");
  const std::string credit_regex = cfg.getString(
      "NETEASE_CREDIT_REGEX",
      R"(^(\s?作?\s*词|\s?作?\s*曲|\s?编\s*曲?|\s?监\s*制?|.*编写|.*和音|.*和声|.*合声|.*提琴|.*录|.*工程|.*工作室|.*设计|.*剪辑|.*制作|.*发行|.*出品|.*后期|.*混音|.*缩混|原唱|翻唱|题字|文案|海报|古筝|二胡|钢琴|吉他|贝斯|笛子|鼓|弦乐|lrc|publish|vocal|guitar|program|produce|write|mix).*(:|：))");

  std::vector<std::pair<std::string, std::string>> headers = {
      {"User-Agent", ua},
  };
  if (!referer.empty()) {
    headers.emplace_back("Referer", referer);
  }

  std::string clean_title = text_utils::removeExtraInfo(text_utils::removeSongFeat(text_utils::normalize(track.title)));
  std::string query = track.artist.empty() ? clean_title : (clean_title + " " + track.artist);
  std::string search_url = base_url + search_path + HttpClient::urlEncode(query);

  if (verbose) std::cerr << "[netease] GET " << search_url << "\n";
  HttpResponse s_resp = http.get(search_url, headers);
  if (!s_resp.ok()) {
    res.error = "No lyrics";
    return res;
  }

  nlohmann::json chosen_song;
  try {
    auto s_json = nlohmann::json::parse(s_resp.body);
    if (!s_json.contains("result") || !s_json["result"].contains("songs") || !s_json["result"]["songs"].is_array() ||
        s_json["result"]["songs"].empty()) {
      res.error = "No lyrics";
      return res;
    }

    const auto& items = s_json["result"]["songs"];
    std::string ne_album = text_utils::normalize(track.album);
    std::string expected_album = text_utils::containsHanCharacter(ne_album)
                                     ? text_utils::toSimplifiedChinese(ne_album)
                                     : ne_album;

    int match_idx = -1;
    if (!expected_album.empty()) {
      for (size_t i = 0; i < items.size(); ++i) {
        std::string alb = items[i].contains("album") && items[i]["album"].is_object()
                              ? items[i]["album"].value("name", "")
                              : "";
        if (text_utils::normalize(alb) == expected_album) {
          match_idx = static_cast<int>(i);
          break;
        }
      }
    }

    if (match_idx == -1 && track.duration_ms > 0) {
      for (size_t i = 0; i < items.size(); ++i) {
        int64_t song_dur = items[i].value("duration", int64_t{0});
        if (song_dur > 0 && std::abs(track.duration_ms - song_dur) < dur_tol_ms) {
          match_idx = static_cast<int>(i);
          break;
        }
      }
    }

    if (match_idx == -1) {
      for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].value("name", "") == clean_title) {
          match_idx = static_cast<int>(i);
          break;
        }
      }
    }

    // CLI-friendly fallback when album & duration aren't supplied: match normalized title + artist
    if (match_idx == -1) {
      const std::string target_norm_title = text_utils::normalizeTitleForMatch(clean_title);
      const std::string target_norm_artist = text_utils::unicodeNfkcLowerAlnum(track.artist);
      for (size_t i = 0; i < items.size(); ++i) {
        std::string cand_title = text_utils::normalizeTitleForMatch(items[i].value("name", ""));
        if (cand_title != target_norm_title) continue;
        if (target_norm_artist.empty()) {
          match_idx = static_cast<int>(i);
          break;
        }
        bool artist_match = false;
        if (items[i].contains("artists") && items[i]["artists"].is_array()) {
          for (const auto& ar : items[i]["artists"]) {
            std::string aname = text_utils::unicodeNfkcLowerAlnum(ar.value("name", ""));
            if (!aname.empty() && (aname == target_norm_artist ||
                                   aname.find(target_norm_artist) != std::string::npos ||
                                   target_norm_artist.find(aname) != std::string::npos)) {
              artist_match = true;
              break;
            }
          }
        }
        if (artist_match) {
          match_idx = static_cast<int>(i);
          break;
        }
      }
    }

    if (match_idx == -1) {
      res.error = "Cannot find matching track";
      return res;
    }
    chosen_song = items[static_cast<size_t>(match_idx)];
  } catch (const std::exception& ex) {
    res.error = ex.what();
    return res;
  }

  int64_t song_id = chosen_song.value("id", int64_t{0});
  if (song_id <= 0) {
    res.error = "Invalid Netease track ID";
    return res;
  }

  res.resolved_title = chosen_song.value("name", "");
  if (chosen_song.contains("album") && chosen_song["album"].is_object()) {
    res.resolved_album = chosen_song["album"].value("name", "");
  }
  res.resolved_duration_ms = chosen_song.value("duration", int64_t{0});
  if (chosen_song.contains("artists") && chosen_song["artists"].is_array() && !chosen_song["artists"].empty()) {
    res.resolved_artist = chosen_song["artists"][0].value("name", "");
  }

  std::string lyric_url = base_url + lyric_path + std::to_string(song_id);
  if (verbose) std::cerr << "[netease] GET " << lyric_url << "\n";
  HttpResponse l_resp = http.get(lyric_url, headers);
  if (!l_resp.ok()) {
    res.error = "No lyrics";
    return res;
  }

  try {
    auto list = nlohmann::json::parse(l_resp.body);

    // 1. Parse klyric (karaoke)
    if (list.contains("klyric") && list["klyric"].is_object() &&
        list["klyric"].contains("lyric") && list["klyric"]["lyric"].is_string()) {
      std::string kstr = list["klyric"]["lyric"].get<std::string>();
      if (!text_utils::trim(kstr).empty()) {
        std::istringstream iss(kstr);
        std::string line;
        while (std::getline(iss, line)) {
          line = text_utils::trim(line);
          if (line.empty()) continue;
          auto parsed = parseNeteaseTimestampLine(line);
          if (parsed.time.empty() || parsed.text.empty()) continue;
          size_t comma = parsed.time.find(',');
          if (comma == std::string::npos) continue;
          try {
            int64_t start_ms = static_cast<int64_t>(std::llround(std::stod(parsed.time.substr(0, comma))));
            int64_t dur_ms = static_cast<int64_t>(std::llround(std::stod(parsed.time.substr(comma + 1))));
            if (!containsCredit(parsed.text, credit_regex)) {
              auto words = breakdownKaraokeLine(parsed.text, start_ms);
              if (!words.empty()) {
                LyricLine kl;
                kl.start_ms = start_ms;
                kl.end_ms = start_ms + std::max<int64_t>(0, dur_ms);
                kl.text = joinWordsText(words);
                kl.words = std::move(words);
                res.karaoke.push_back(std::move(kl));
              }
            }
          } catch (...) {
          }
        }
      }
    }

    // 2. Parse lrc (synced & unsynced)
    if (list.contains("lrc") && list["lrc"].is_object() &&
        list["lrc"].contains("lyric") && list["lrc"]["lyric"].is_string()) {
      std::string lstr = list["lrc"]["lyric"].get<std::string>();
      if (!text_utils::trim(lstr).empty()) {
        res.raw_lrc = lstr;
        std::istringstream iss(lstr);
        std::string line;
        bool no_lyrics = false;
        while (std::getline(iss, line)) {
          line = text_utils::trim(line);
          if (line.empty()) continue;
          auto parsed = parseNeteaseTimestampLine(line);
          if (parsed.text == inst_text) {
            no_lyrics = true;
            break;
          }
          if (parsed.text.empty() || containsCredit(parsed.text, credit_regex)) continue;

          LyricLine ul;
          ul.text = parsed.text;
          res.unsynced.push_back(ul);

          if (!parsed.time.empty()) {
            if (auto ms = text_utils::parseLrcTimestampMs(parsed.time)) {
              LyricLine sl;
              sl.start_ms = *ms;
              sl.text = parsed.text;
              res.synced.push_back(std::move(sl));
            }
          }
        }
        if (no_lyrics) {
          res.synced.clear();
          res.unsynced.clear();
        }
      }
    }

    // 3. Parse tlyric (translation)
    if (list.contains("tlyric") && list["tlyric"].is_object() &&
        list["tlyric"].contains("lyric") && list["tlyric"]["lyric"].is_string()) {
      std::string tstr = list["tlyric"]["lyric"].get<std::string>();
      if (!text_utils::trim(tstr).empty()) {
        std::unordered_map<int64_t, std::string> trans_by_time;
        std::istringstream iss(tstr);
        std::string line;
        while (std::getline(iss, line)) {
          line = text_utils::trim(line);
          if (line.empty()) continue;
          auto parsed = parseNeteaseTimestampLine(line);
          if (parsed.time.empty() || parsed.text.empty() || containsCredit(parsed.text, credit_regex)) continue;
          if (auto ms = text_utils::parseLrcTimestampMs(parsed.time)) {
            trans_by_time[*ms] = parsed.text;
            LyricLine tl;
            tl.start_ms = *ms;
            tl.text = parsed.text;
            res.translation.push_back(std::move(tl));
          }
        }
        for (auto& sl : res.synced) {
          auto it = trans_by_time.find(sl.start_ms);
          if (it != trans_by_time.end()) sl.translation_text = it->second;
        }
        for (auto& kl : res.karaoke) {
          auto it = trans_by_time.find(kl.start_ms);
          if (it != trans_by_time.end()) kl.translation_text = it->second;
        }
      }
    }
  } catch (const std::exception& ex) {
    res.error = ex.what();
    return res;
  }

  if (!res.hasAny()) {
    res.error = "No lyrics";
  }
  return res;
}

}  // namespace lyrics_pot
