#include "lyrics_pot/providers/ttml_provider.hpp"

#include "lyrics_pot/text_utils.hpp"
#include "lyrics_pot/ttml_codec.hpp"

#include <nlohmann/json.hpp>

#include <iostream>

namespace lyrics_pot {

namespace {

std::string expandTemplate(std::string tpl, const TrackInfo& track, const std::string& id = "") {
  std::string q = track.artist.empty() ? track.title : (track.title + " " + track.artist);
  tpl = text_utils::replaceAll(tpl, "{title}", HttpClient::urlEncode(track.title));
  tpl = text_utils::replaceAll(tpl, "{artist}", HttpClient::urlEncode(track.artist));
  tpl = text_utils::replaceAll(tpl, "{album}", HttpClient::urlEncode(track.album));
  tpl = text_utils::replaceAll(tpl, "{duration}", std::to_string(track.duration_ms / 1000));
  tpl = text_utils::replaceAll(tpl, "{duration_ms}", std::to_string(track.duration_ms));
  tpl = text_utils::replaceAll(tpl, "{isrc}", HttpClient::urlEncode(track.isrc));
  tpl = text_utils::replaceAll(tpl, "{query}", HttpClient::urlEncode(q));
  tpl = text_utils::replaceAll(tpl, "{id}", HttpClient::urlEncode(id));
  return tpl;
}

std::string extractTtmlFromBody(const std::string& body, const std::string& json_field) {
  std::string trimmed = text_utils::trim(body);
  if (trimmed.empty()) return "";
  if (trimmed.front() == '<') {
    return body;
  }
  if (trimmed.front() == '{') {
    try {
      auto j = nlohmann::json::parse(trimmed);
      if (!json_field.empty() && j.contains(json_field) && j[json_field].is_string()) {
        return j[json_field].get<std::string>();
      }
      for (const char* key : {"ttml", "lyrics", "content", "xml"}) {
        if (j.contains(key) && j[key].is_string()) {
          return j[key].get<std::string>();
        }
      }
    } catch (...) {
    }
  }
  return "";
}

}  // namespace

bool TtmlProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_TTML_ENABLED", false);
}

LyricsResult TtmlProvider::fetch(const TrackInfo& track,
                                 const EnvConfig& cfg,
                                 const HttpClient& http,
                                 bool /*want_enhanced*/,
                                 bool verbose) const {
  LyricsResult res;
  res.uri = track.uri;
  res.provider = "TTML";

  const std::string search_tpl = cfg.getString("TTML_SEARCH_URL", "");
  const std::string lyrics_tpl = cfg.getString("TTML_LYRICS_URL", "");
  const std::string json_field = cfg.getString("TTML_JSON_FIELD", "");
  auto headers = HttpClient::parseHeaderList(cfg.getString("TTML_HEADERS", ""));

  if (search_tpl.empty() && lyrics_tpl.empty()) {
    res.error = "TTML provider URLs not configured in .env";
    return res;
  }

  std::string ttml_xml;
  if (!lyrics_tpl.empty() && lyrics_tpl.find("{id}") == std::string::npos) {
    std::string url = expandTemplate(lyrics_tpl, track);
    if (verbose) std::cerr << "[ttml] GET " << url << "\n";
    HttpResponse resp = http.get(url, headers);
    if (resp.ok()) {
      ttml_xml = extractTtmlFromBody(resp.body, json_field);
    }
  }

  if (ttml_xml.empty() && !search_tpl.empty()) {
    std::string s_url = expandTemplate(search_tpl, track);
    if (verbose) std::cerr << "[ttml] Search GET " << s_url << "\n";
    HttpResponse s_resp = http.get(s_url, headers);
    if (s_resp.ok()) {
      ttml_xml = extractTtmlFromBody(s_resp.body, json_field);
      if (ttml_xml.empty() && !lyrics_tpl.empty()) {
        // Check if search returned JSON with id or url
        try {
          auto j = nlohmann::json::parse(s_resp.body);
          std::string found_id;
          std::string found_url;
          if (j.is_array() && !j.empty()) j = j[0];
          if (j.is_object()) {
            if (j.contains("id")) {
              found_id = j["id"].is_string() ? j["id"].get<std::string>() : std::to_string(j["id"].get<int64_t>());
            }
            if (j.contains("url") && j["url"].is_string()) {
              found_url = j["url"].get<std::string>();
            } else if (j.contains("ttml_url") && j["ttml_url"].is_string()) {
              found_url = j["ttml_url"].get<std::string>();
            }
          }
          std::string l_url = !found_url.empty() ? found_url
                                                 : (!found_id.empty() ? expandTemplate(lyrics_tpl, track, found_id) : "");
          if (!l_url.empty()) {
            if (verbose) std::cerr << "[ttml] GET " << l_url << "\n";
            HttpResponse l_resp = http.get(l_url, headers);
            if (l_resp.ok()) {
              ttml_xml = extractTtmlFromBody(l_resp.body, json_field);
            }
          }
        } catch (...) {
        }
      }
    }
  }

  if (ttml_xml.empty()) {
    res.error = "No lyrics";
    return res;
  }

  auto parsed = ttml_codec::parse(ttml_xml, track.duration_ms);
  res.karaoke = std::move(parsed.karaoke);
  res.synced = std::move(parsed.synced);
  res.unsynced = std::move(parsed.unsynced);
  res.language = std::move(parsed.language);
  res.raw_ttml = std::move(ttml_xml);

  if (!res.hasAny()) {
    res.error = "Failed to parse TTML lyrics";
  }
  return res;
}

}  // namespace lyrics_pot
