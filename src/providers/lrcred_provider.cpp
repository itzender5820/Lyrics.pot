#include "lyrics_pot/providers/lrcred_provider.hpp"

#include "lyrics_pot/lyricsfile_codec.hpp"
#include "lyrics_pot/text_utils.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>

namespace lyrics_pot {

bool LrcRedProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_LRCRED_ENABLED", true);
}

LyricsResult LrcRedProvider::fetch(const TrackInfo& track,
                                   const EnvConfig& cfg,
                                   const HttpClient& http,
                                   bool /*want_enhanced*/,
                                   bool verbose) const {
  LyricsResult fail;
  fail.uri = track.uri;
  fail.provider = "lrc.red";

  const std::string base_url = cfg.getString("LRCRED_BASE_URL", "https://lrc.red");
  const std::string search_path = cfg.getString("LRCRED_SEARCH_PATH", "/search.json");
  const std::string track_prefix = cfg.getString("LRCRED_TRACK_PATH_PREFIX", "/s/");
  const std::string client_id = cfg.getString("LRCRED_CLIENT_ID", "Spicetify/2.42.0 (https://github.com/spicetify/cli)");
  const int64_t dur_tol = cfg.getInt64("LRCRED_DURATION_TOLERANCE_SEC", 5);

  std::vector<std::pair<std::string, std::string>> headers = {
      {"X-Client-ID", client_id},
  };

  nlohmann::json matched_track;
  bool found_track = false;

  if (!track.isrc.empty() && text_utils::isValidIsrc(track.isrc)) {
    std::string isrc_url = base_url + track_prefix + text_utils::toUpperAscii(track.isrc) + ".json";
    if (verbose) std::cerr << "[lrcred] GET " << isrc_url << "\n";
    HttpResponse resp = http.get(isrc_url, headers);
    if (resp.ok()) {
      try {
        matched_track = nlohmann::json::parse(resp.body);
        if (matched_track.is_object() && matched_track.contains("isrc")) {
          found_track = true;
        }
      } catch (...) {
      }
    }
  }

  if (!found_track) {
    std::string q = track.artist.empty() ? track.title : (track.title + " " + track.artist);
    std::string search_url = base_url + search_path + "?q=" + HttpClient::urlEncode(q);
    if (verbose) std::cerr << "[lrcred] GET " << search_url << "\n";
    HttpResponse resp = http.get(search_url, headers);
    if (!resp.ok()) {
      fail.error = "lrc.red request failed";
      return fail;
    }

    try {
      auto search_json = nlohmann::json::parse(resp.body);
      if (!search_json.contains("hits") || !search_json["hits"].is_array()) {
        fail.error = "No lyrics";
        return fail;
      }

      const std::string norm_target_title = text_utils::normalizeTitleForMatch(track.title);
      const std::string norm_exact_title = text_utils::unicodeNfkcLowerAlnum(track.title);
      const std::string norm_exact_album = text_utils::unicodeNfkcLowerAlnum(track.album);
      const double target_dur_sec = static_cast<double>(track.duration_ms) / 1000.0;

      std::vector<std::string> norm_artists;
      for (const auto& a : track.artists) {
        std::string na = text_utils::unicodeNfkcLowerAlnum(a);
        if (!na.empty()) norm_artists.push_back(na);
      }
      if (!track.artist.empty()) {
        std::string na = text_utils::unicodeNfkcLowerAlnum(track.artist);
        if (!na.empty()) norm_artists.push_back(na);
      }

      std::vector<nlohmann::json> matches;
      for (const auto& hit : search_json["hits"]) {
        if (!hit.is_object()) continue;
        std::string h_title = hit.value("title", "");
        std::string h_artist = hit.value("artist", "");
        double h_dur = hit.value("duration", 0.0);

        if (text_utils::normalizeTitleForMatch(h_title) != norm_target_title) {
          continue;
        }

        if (!norm_artists.empty()) {
          std::string padded_h_artist = " " + text_utils::unicodeNfkcLowerAlnum(h_artist) + " ";
          bool artist_ok = false;
          for (const auto& na : norm_artists) {
            if (padded_h_artist.find(" " + na + " ") != std::string::npos) {
              artist_ok = true;
              break;
            }
          }
          if (!artist_ok) continue;
        }

        if (track.duration_ms > 0 && h_dur > 0.0 && std::abs(h_dur - target_dur_sec) > static_cast<double>(dur_tol)) {
          continue;
        }

        matches.push_back(hit);
      }

      if (matches.empty()) {
        fail.error = "No lyrics";
        return fail;
      }

      std::sort(matches.begin(), matches.end(), [&](const nlohmann::json& a, const nlohmann::json& b) {
        int a_title_exact = (text_utils::unicodeNfkcLowerAlnum(a.value("title", "")) == norm_exact_title) ? 1 : 0;
        int b_title_exact = (text_utils::unicodeNfkcLowerAlnum(b.value("title", "")) == norm_exact_title) ? 1 : 0;
        if (a_title_exact != b_title_exact) return b_title_exact < a_title_exact;

        if (!norm_exact_album.empty()) {
          int a_alb = (text_utils::unicodeNfkcLowerAlnum(a.value("album", "")) == norm_exact_album) ? 1 : 0;
          int b_alb = (text_utils::unicodeNfkcLowerAlnum(b.value("album", "")) == norm_exact_album) ? 1 : 0;
          if (a_alb != b_alb) return b_alb < a_alb;
        }

        double a_diff = std::abs(a.value("duration", 0.0) - target_dur_sec);
        double b_diff = std::abs(b.value("duration", 0.0) - target_dur_sec);
        return a_diff < b_diff;
      });

      matched_track = matches.front();
      found_track = true;
    } catch (const std::exception& ex) {
      fail.error = ex.what();
      return fail;
    }
  }

  std::string isrc = matched_track.value("isrc", "");
  if (isrc.empty()) {
    fail.error = "No lyrics";
    return fail;
  }

  std::string yaml_url = base_url + track_prefix + HttpClient::urlEncode(isrc) + ".lyricsfile.yaml";
  if (verbose) std::cerr << "[lrcred] GET " << yaml_url << "\n";
  HttpResponse yaml_resp = http.get(yaml_url, headers);
  if (!yaml_resp.ok()) {
    fail.error = "No lyrics";
    return fail;
  }

  LyricsResult parsed = lyricsfile_codec::parseYaml(yaml_resp.body, track.duration_ms);
  if (!parsed.error.empty() || !parsed.hasUnsynced()) {
    fail.error = parsed.error.empty() ? "No lyrics" : parsed.error;
    return fail;
  }

  parsed.uri = track.uri;
  parsed.provider = "lrc.red";
  parsed.resolved_isrc = isrc;
  if (parsed.resolved_title.empty()) parsed.resolved_title = matched_track.value("title", "");
  if (parsed.resolved_artist.empty()) parsed.resolved_artist = matched_track.value("artist", "");
  if (parsed.resolved_album.empty()) parsed.resolved_album = matched_track.value("album", "");
  if (parsed.resolved_duration_ms == 0 && matched_track.contains("duration") && matched_track["duration"].is_number()) {
    parsed.resolved_duration_ms = static_cast<int64_t>(std::llround(matched_track["duration"].get<double>() * 1000.0));
  }
  return parsed;
}

}  // namespace lyrics_pot
