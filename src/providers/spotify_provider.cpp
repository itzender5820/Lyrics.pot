#include "lyrics_pot/providers/spotify_provider.hpp"

#include "lyrics_pot/text_utils.hpp"

#include <nlohmann/json.hpp>

#include <iostream>

namespace lyrics_pot {

bool SpotifyProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_SPOTIFY_ENABLED", false);
}

LyricsResult SpotifyProvider::fetch(const TrackInfo& track,
                                    const EnvConfig& cfg,
                                    const HttpClient& http,
                                    bool /*want_enhanced*/,
                                    bool verbose) const {
  LyricsResult res;
  res.uri = track.uri;
  res.provider = "Spotify";

  const std::string base_url = cfg.getString("SPOTIFY_BASE_URL", "https://spclient.wg.spotify.com");
  const std::string lyrics_path = cfg.getString("SPOTIFY_LYRICS_PATH", "/color-lyrics/v2/track/");
  const std::string query_params = cfg.getString("SPOTIFY_QUERY_PARAMS", "?format=json&vocalRemoval=false&market=from_token");
  const std::string token_url = cfg.getString("SPOTIFY_TOKEN_URL",
                                              "https://open.spotify.com/get_access_token?reason=transport&productType=web_player");
  const std::string search_url = cfg.getString("SPOTIFY_SEARCH_URL", "https://api.spotify.com/v1/search");
  const bool search_enabled = cfg.getBool("SPOTIFY_SEARCH_ENABLED", false);
  const std::string ua = cfg.getString("SPOTIFY_USER_AGENT", "Mozilla/5.0");

  std::string bearer = cfg.getString("SPOTIFY_BEARER_TOKEN", "");
  const std::string sp_dc = cfg.getString("SPOTIFY_SP_DC", "");

  if (bearer.empty() && !sp_dc.empty()) {
    std::vector<std::pair<std::string, std::string>> tok_headers = {
        {"Cookie", "sp_dc=" + sp_dc},
        {"User-Agent", ua},
        {"App-Platform", "WebPlayer"},
    };
    if (verbose) std::cerr << "[spotify] Fetching access token via SPOTIFY_TOKEN_URL\n";
    HttpResponse t_resp = http.get(token_url, tok_headers);
    if (t_resp.ok()) {
      try {
        auto tj = nlohmann::json::parse(t_resp.body);
        bearer = tj.value("accessToken", "");
      } catch (...) {
      }
    }
  }

  if (bearer.empty()) {
    res.error = "Spotify credentials not configured (SPOTIFY_BEARER_TOKEN or SPOTIFY_SP_DC)";
    return res;
  }

  std::string track_id = text_utils::extractSpotifyTrackId(track.uri);
  if (track_id.empty() && search_enabled && !track.title.empty()) {
    std::string q = track.artist.empty() ? track.title : (track.title + " " + track.artist);
    std::string s_url = search_url + "?type=track&limit=1&q=" + HttpClient::urlEncode(q);
    if (verbose) std::cerr << "[spotify] Search GET " << s_url << "\n";
    HttpResponse s_resp = http.get(s_url, {
        {"Authorization", "Bearer " + bearer},
        {"User-Agent", ua},
    });
    if (s_resp.ok()) {
      try {
        auto sj = nlohmann::json::parse(s_resp.body);
        track_id = sj["tracks"]["items"].at(0).value("id", "");
        if (!track_id.empty()) {
          res.uri = "spotify:track:" + track_id;
        }
      } catch (...) {
      }
    }
  }

  if (track_id.empty()) {
    res.error = "Spotify track URI/ID required (pass --uri or enable SPOTIFY_SEARCH_ENABLED)";
    return res;
  }

  std::string url = base_url + lyrics_path + track_id + query_params;
  if (verbose) std::cerr << "[spotify] GET " << url << "\n";
  HttpResponse resp = http.get(url, {
      {"Authorization", "Bearer " + bearer},
      {"App-Platform", "WebPlayer"},
      {"User-Agent", ua},
  });

  if (!resp.ok()) {
    res.error = "Request error";
    return res;
  }

  try {
    auto body = nlohmann::json::parse(resp.body);
    if (!body.contains("lyrics") || !body["lyrics"].is_object()) {
      res.error = "No lyrics";
      return res;
    }

    const auto& lyrics = body["lyrics"];
    const std::string sync_type = lyrics.value("syncType", "");
    const auto& lines = lyrics.at("lines");
    if (!lines.is_array() || lines.empty()) {
      res.error = "No lyrics";
      return res;
    }

    for (const auto& line : lines) {
      std::string words_str = line.value("words", "");
      int64_t start_ms = 0;
      if (line.contains("startTimeMs")) {
        if (line["startTimeMs"].is_string()) {
          try {
            start_ms = std::stoll(line["startTimeMs"].get<std::string>());
          } catch (...) {
          }
        } else if (line["startTimeMs"].is_number()) {
          start_ms = line["startTimeMs"].get<int64_t>();
        }
      }

      if (sync_type == "LINE_SYNCED" || sync_type == "SYLLABLE_SYNCED") {
        LyricLine sl;
        sl.start_ms = start_ms;
        sl.text = words_str;
        res.synced.push_back(sl);
      }

      if (sync_type == "SYLLABLE_SYNCED" && line.contains("syllables") && line["syllables"].is_array() &&
          !line["syllables"].empty()) {
        LyricLine kl;
        kl.start_ms = start_ms;
        kl.text = words_str;
        for (const auto& syl : line["syllables"]) {
          int64_t s_start = start_ms;
          int64_t s_end = start_ms;
          if (syl.contains("startTimeMs")) {
            s_start = syl["startTimeMs"].is_string() ? std::stoll(syl["startTimeMs"].get<std::string>())
                                                     : syl["startTimeMs"].get<int64_t>();
          }
          if (syl.contains("endTimeMs")) {
            s_end = syl["endTimeMs"].is_string() ? std::stoll(syl["endTimeMs"].get<std::string>())
                                                 : syl["endTimeMs"].get<int64_t>();
          }
          int64_t chars_start = syl.value("charsStartIndex", int64_t{0});
          int64_t num_chars = syl.value("numChars", int64_t{0});
          std::string syl_text;
          if (chars_start >= 0 && num_chars > 0 &&
              static_cast<size_t>(chars_start + num_chars) <= words_str.size()) {
            syl_text = words_str.substr(static_cast<size_t>(chars_start), static_cast<size_t>(num_chars));
          }
          if (!syl_text.empty()) {
            kl.words.push_back({syl_text, s_start, s_end, std::max<int64_t>(0, s_end - s_start), false});
          }
        }
        if (!kl.words.empty()) {
          kl.end_ms = kl.words.back().end_ms;
          res.karaoke.push_back(std::move(kl));
        }
      }

      LyricLine ul;
      ul.text = words_str;
      res.unsynced.push_back(std::move(ul));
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
