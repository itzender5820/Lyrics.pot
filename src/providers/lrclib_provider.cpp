#include "lyrics_pot/providers/lrclib_provider.hpp"

#include "lyrics_pot/lrc_codec.hpp"
#include "lyrics_pot/lyricsfile_codec.hpp"
#include "lyrics_pot/text_utils.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <iostream>
#include <sstream>

namespace lyrics_pot {

namespace {

LyricsResult parseLrclibPayload(const nlohmann::json& data,
                                const TrackInfo& track,
                                bool verbose) {
  LyricsResult res;
  res.provider = "LRCLIB";
  res.uri = track.uri;

  if (data.contains("trackName") && data["trackName"].is_string()) {
    res.resolved_title = data["trackName"].get<std::string>();
  } else if (data.contains("name") && data["name"].is_string()) {
    res.resolved_title = data["name"].get<std::string>();
  }
  if (data.contains("artistName") && data["artistName"].is_string()) {
    res.resolved_artist = data["artistName"].get<std::string>();
  }
  if (data.contains("albumName") && data["albumName"].is_string()) {
    res.resolved_album = data["albumName"].get<std::string>();
  }
  if (data.contains("duration") && data["duration"].is_number()) {
    res.resolved_duration_ms = static_cast<int64_t>(std::llround(data["duration"].get<double>() * 1000.0));
  }

  const bool is_instrumental = data.value("instrumental", false);
  res.instrumental = is_instrumental;

  if (data.contains("lyricsfile") && data["lyricsfile"].is_string()) {
    std::string yaml_text = data["lyricsfile"].get<std::string>();
    if (!text_utils::trim(yaml_text).empty()) {
      auto parsed = lyricsfile_codec::parseYaml(yaml_text, track.duration_ms);
      if (parsed.error.empty() && parsed.hasAny()) {
        parsed.provider = "LRCLIB";
        parsed.uri = track.uri;
        if (parsed.resolved_title.empty()) parsed.resolved_title = res.resolved_title;
        if (parsed.resolved_artist.empty()) parsed.resolved_artist = res.resolved_artist;
        if (parsed.resolved_album.empty()) parsed.resolved_album = res.resolved_album;
        if (parsed.resolved_duration_ms == 0) parsed.resolved_duration_ms = res.resolved_duration_ms;
        return parsed;
      } else if (verbose && !parsed.error.empty()) {
        std::cerr << "[lrclib] Lyricsfile YAML parse warning: " << parsed.error << "\n";
      }
    }
  }

  if (is_instrumental) {
    LyricLine inst;
    inst.start_ms = 0;
    inst.text = "♪ Instrumental ♪";
    res.synced.push_back(inst);
    res.unsynced.push_back(inst);
    return res;
  }

  if (data.contains("syncedLyrics") && data["syncedLyrics"].is_string()) {
    std::string synced_str = data["syncedLyrics"].get<std::string>();
    if (!text_utils::trim(synced_str).empty()) {
      res.raw_lrc = synced_str;
      auto parsed_lrc = lrc_codec::parse(synced_str, res.resolved_duration_ms > 0 ? res.resolved_duration_ms : track.duration_ms);
      res.karaoke = std::move(parsed_lrc.karaoke);
      res.synced = std::move(parsed_lrc.synced);
      res.unsynced = std::move(parsed_lrc.unsynced);
    }
  }

  if (data.contains("plainLyrics") && data["plainLyrics"].is_string()) {
    std::string plain_str = data["plainLyrics"].get<std::string>();
    if (!text_utils::trim(plain_str).empty()) {
      auto parsed_plain = lrc_codec::parse(plain_str);
      if (!parsed_plain.unsynced.empty()) {
        res.unsynced = std::move(parsed_plain.unsynced);
      }
    }
  }

  if (res.unsynced.empty() && !res.synced.empty()) {
    for (const auto& l : res.synced) {
      LyricLine u;
      u.text = l.text;
      res.unsynced.push_back(std::move(u));
    }
  }

  if (!res.hasAny()) {
    res.error = "No lyrics";
  }
  return res;
}

const nlohmann::json* pickBestSearchCandidate(const nlohmann::json& arr,
                                              const TrackInfo& track,
                                              int64_t dur_tolerance_sec,
                                              bool want_enhanced) {
  if (!arr.is_array() || arr.empty()) return nullptr;

  const std::string target_title = text_utils::normalizeTitleForMatch(track.title);
  const std::string target_artist = text_utils::unicodeNfkcLowerAlnum(track.artist);
  const std::string target_album = text_utils::unicodeNfkcLowerAlnum(track.album);
  const double target_dur_sec = static_cast<double>(track.duration_ms) / 1000.0;

  const nlohmann::json* best = nullptr;
  int best_score = -100000;

  for (const auto& item : arr) {
    if (!item.is_object()) continue;
    int score = 0;

    std::string cand_title = item.value("trackName", item.value("name", ""));
    std::string cand_artist = item.value("artistName", "");
    std::string cand_album = item.value("albumName", "");
    double cand_dur = item.value("duration", 0.0);

    std::string norm_title = text_utils::normalizeTitleForMatch(cand_title);
    std::string norm_artist = text_utils::unicodeNfkcLowerAlnum(cand_artist);
    std::string norm_album = text_utils::unicodeNfkcLowerAlnum(cand_album);

    if (!target_title.empty() && norm_title == target_title) {
      score += 100;
    } else if (!target_title.empty() && norm_title.find(target_title) != std::string::npos) {
      score += 40;
    }

    if (!target_artist.empty()) {
      if (norm_artist == target_artist) {
        score += 100;
      } else if ((" " + norm_artist + " ").find(" " + target_artist + " ") != std::string::npos) {
        score += 70;
      } else {
        score -= 50;
      }
    }

    if (!target_album.empty() && norm_album == target_album) {
      score += 30;
    }

    if (track.duration_ms > 0 && cand_dur > 0.0) {
      double diff = std::abs(cand_dur - target_dur_sec);
      if (diff <= static_cast<double>(dur_tolerance_sec)) {
        score += 50 - static_cast<int>(diff * 5.0);
      } else {
        score -= 80;
      }
    }

    bool has_word_sync = item.value("hasWordSync", false) ||
                         (item.contains("lyricsfile") && item["lyricsfile"].is_string() &&
                          !text_utils::trim(item["lyricsfile"].get<std::string>()).empty());
    bool has_synced = item.contains("syncedLyrics") && item["syncedLyrics"].is_string() &&
                      !text_utils::trim(item["syncedLyrics"].get<std::string>()).empty();
    bool has_plain = item.contains("plainLyrics") && item["plainLyrics"].is_string() &&
                     !text_utils::trim(item["plainLyrics"].get<std::string>()).empty();

    if (want_enhanced && has_word_sync) score += 200;
    else if (has_word_sync) score += 25;
    if (has_synced) score += 15;
    if (has_plain) score += 5;

    if (score > best_score) {
      best_score = score;
      best = &item;
    }
  }
  return best;
}

}  // namespace

bool LrclibProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_LRCLIB_ENABLED", true);
}

LyricsResult LrclibProvider::fetch(const TrackInfo& track,
                                   const EnvConfig& cfg,
                                   const HttpClient& http,
                                   bool want_enhanced,
                                   bool verbose) const {
  const std::string base_url = cfg.getString("LRCLIB_BASE_URL", "https://lrclib.net");
  const std::string get_path = cfg.getString("LRCLIB_GET_PATH", "/api/get");
  const std::string search_path = cfg.getString("LRCLIB_SEARCH_PATH", "/api/search");
  const bool search_fallback = cfg.getBool("LRCLIB_SEARCH_FALLBACK", true);
  const std::string user_agent = cfg.getString("LRCLIB_USER_AGENT", "spicetify v2.42.0 (https://github.com/spicetify/cli)");
  const int64_t dur_tol = cfg.getInt64("LRCLIB_DURATION_TOLERANCE_SEC", 5);

  std::vector<std::pair<std::string, std::string>> headers = {
      {"x-user-agent", user_agent},
  };

  std::ostringstream url;
  url << base_url << get_path << "?track_name=" << HttpClient::urlEncode(track.title);
  if (!track.artist.empty()) {
    url << "&artist_name=" << HttpClient::urlEncode(track.artist);
  }
  if (!track.album.empty()) {
    url << "&album_name=" << HttpClient::urlEncode(track.album);
  }
  if (track.duration_ms > 0) {
    double sec = static_cast<double>(track.duration_ms) / 1000.0;
    url << "&duration=" << sec;
  }

  if (verbose) {
    std::cerr << "[lrclib] GET " << url.str() << "\n";
  }

  LyricsResult get_result;
  get_result.error = "Track not found";
  get_result.uri = track.uri;

  HttpResponse resp = http.get(url.str(), headers);
  if (resp.ok()) {
    try {
      auto data = nlohmann::json::parse(resp.body);
      get_result = parseLrclibPayload(data, track, verbose);
      if (get_result.error.empty() && (!want_enhanced || get_result.hasKaraoke())) {
        return get_result;
      }
    } catch (const std::exception& ex) {
      if (verbose) {
        std::cerr << "[lrclib] JSON parse error on /api/get: " << ex.what() << "\n";
      }
    }
  } else if (verbose) {
    std::cerr << "[lrclib] /api/get returned status " << resp.status_code
              << (resp.error.empty() ? "" : (" (" + resp.error + ")")) << "\n";
  }

  if (!search_fallback) {
    return get_result;
  }

  // Fallback to /api/search when /api/get misses or lacks enhanced word sync
  std::vector<std::string> search_urls;
  {
    std::ostringstream s1;
    s1 << base_url << search_path << "?track_name=" << HttpClient::urlEncode(track.title);
    if (!track.artist.empty()) {
      s1 << "&artist_name=" << HttpClient::urlEncode(track.artist);
    }
    search_urls.push_back(s1.str());
  }
  {
    std::string q = track.artist.empty() ? track.title : (track.title + " " + track.artist);
    search_urls.push_back(base_url + search_path + "?q=" + HttpClient::urlEncode(q));
  }

  for (const auto& s_url : search_urls) {
    if (verbose) {
      std::cerr << "[lrclib] Search GET " << s_url << "\n";
    }
    HttpResponse s_resp = http.get(s_url, headers);
    if (!s_resp.ok()) continue;
    try {
      auto arr = nlohmann::json::parse(s_resp.body);
      if (const nlohmann::json* best = pickBestSearchCandidate(arr, track, dur_tol, want_enhanced)) {
        LyricsResult search_res = parseLrclibPayload(*best, track, verbose);
        if (search_res.error.empty()) {
          if (want_enhanced && !search_res.hasKaraoke() && get_result.error.empty() && get_result.hasAny()) {
            return get_result;
          }
          return search_res;
        }
      }
    } catch (const std::exception& ex) {
      if (verbose) {
        std::cerr << "[lrclib] JSON parse error on /api/search: " << ex.what() << "\n";
      }
    }
  }

  return get_result;
}

}  // namespace lyrics_pot
