#include "lyrics_pot/providers/genius_provider.hpp"

#include "lyrics_pot/text_utils.hpp"

#include <libxml/HTMLparser.h>
#include <libxml/xpath.h>
#include <nlohmann/json.hpp>

#include <iostream>
#include <memory>
#include <sstream>
#include <unordered_set>

namespace lyrics_pot {

namespace {

struct XmlDocDeleter {
  void operator()(xmlDocPtr doc) const {
    if (doc) xmlFreeDoc(doc);
  }
};
struct XmlXPathCtxDeleter {
  void operator()(xmlXPathContextPtr ctx) const {
    if (ctx) xmlXPathFreeContext(ctx);
  }
};
struct XmlXPathObjDeleter {
  void operator()(xmlXPathObjectPtr obj) const {
    if (obj) xmlXPathFreeObject(obj);
  }
};

void extractNodeText(xmlNodePtr node, std::string& out) {
  for (xmlNodePtr cur = node->children; cur != nullptr; cur = cur->next) {
    if (cur->type == XML_TEXT_NODE || cur->type == XML_CDATA_SECTION_NODE) {
      if (cur->content) {
        out += reinterpret_cast<const char*>(cur->content);
      }
    } else if (cur->type == XML_ELEMENT_NODE) {
      std::string name = cur->name ? reinterpret_cast<const char*>(cur->name) : "";
      if (name == "br") {
        out.push_back('\n');
      } else {
        extractNodeText(cur, out);
      }
    }
  }
}

std::string extractGeniusHtmlLyrics(const std::string& html,
                                    const std::string& attr_name,
                                    const std::string& attr_val,
                                    std::string& raw_html_out) {
  std::unique_ptr<xmlDoc, XmlDocDeleter> doc(
      htmlReadMemory(html.c_str(), static_cast<int>(html.size()), nullptr, "UTF-8",
                     HTML_PARSE_RECOVER | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING));
  if (!doc) return "";

  std::unique_ptr<xmlXPathContext, XmlXPathCtxDeleter> ctx(xmlXPathNewContext(doc.get()));
  if (!ctx) return "";

  std::string xpath = "//div[@" + attr_name + "='" + attr_val + "']";
  std::unique_ptr<xmlXPathObject, XmlXPathObjDeleter> obj(
      xmlXPathEvalExpression(reinterpret_cast<const xmlChar*>(xpath.c_str()), ctx.get()));
  if (!obj || !obj->nodesetval || obj->nodesetval->nodeNr == 0) {
    return "";
  }

  std::string plain;
  std::string html_acc;
  for (int i = 0; i < obj->nodesetval->nodeNr; ++i) {
    xmlNodePtr node = obj->nodesetval->nodeTab[i];
    if (!node) continue;
    if (!plain.empty() && plain.back() != '\n') plain.push_back('\n');
    extractNodeText(node, plain);

    xmlBufferPtr buf = xmlBufferCreate();
    if (buf) {
      xmlNodeDump(buf, doc.get(), node, 0, 0);
      if (const xmlChar* xml_content = xmlBufferContent(buf)) {
        html_acc += reinterpret_cast<const char*>(xml_content);
        html_acc += "<br>";
      }
      xmlBufferFree(buf);
    }
  }
  raw_html_out = std::move(html_acc);
  return text_utils::trim(plain);
}

}  // namespace

bool GeniusProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_GENIUS_ENABLED", true);
}

LyricsResult GeniusProvider::fetch(const TrackInfo& track,
                                   const EnvConfig& cfg,
                                   const HttpClient& http,
                                   bool /*want_enhanced*/,
                                   bool verbose) const {
  LyricsResult res;
  res.uri = track.uri;
  res.provider = "Genius";

  const std::string api_base = cfg.getString("GENIUS_API_BASE_URL", "https://genius.com/api");
  const std::string search_path = cfg.getString("GENIUS_SEARCH_PATH", "/search/song");
  const int per_page = cfg.getInt("GENIUS_PER_PAGE", 20);
  const int version_index = cfg.getInt("GENIUS_VERSION_INDEX", 0);
  const std::string access_token = cfg.getString("GENIUS_ACCESS_TOKEN", "");
  const std::string ua = cfg.getString(
      "GENIUS_USER_AGENT",
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/125.0.0.0 Safari/537.36");
  const std::string selector_attr = cfg.getString("GENIUS_LYRICS_SELECTOR_ATTR", "data-lyrics-container");
  const std::string selector_val = cfg.getString("GENIUS_LYRICS_SELECTOR_VAL", "true");

  std::vector<std::pair<std::string, std::string>> headers = {
      {"User-Agent", ua},
      {"Accept", "application/json, text/html;q=0.9, */*;q=0.8"},
  };
  if (!access_token.empty()) {
    headers.emplace_back("Authorization", "Bearer " + access_token);
  }

  std::vector<std::string> titles;
  std::unordered_set<std::string> seen;
  auto push_title = [&](const std::string& t) {
    if (!t.empty() && seen.insert(t).second) {
      titles.push_back(t);
    }
  };

  std::string no_extra = text_utils::removeExtraInfo(track.title);
  push_title(track.title);
  push_title(no_extra);
  push_title(text_utils::removeSongFeat(track.title));
  push_title(text_utils::removeSongFeat(no_extra));

  std::vector<GeniusVersion> versions;
  std::string chosen_plain;
  std::string chosen_html;

  for (const auto& t : titles) {
    std::string q = track.artist.empty() ? t : (track.artist + " " + t);
    std::string url = api_base + search_path + "?per_page=" + std::to_string(per_page) +
                      "&q=" + HttpClient::urlEncode(q);
    if (verbose) std::cerr << "[genius] GET " << url << "\n";

    HttpResponse s_resp = http.get(url, headers);
    if (!s_resp.ok()) {
      if (verbose) {
        std::cerr << "[genius] Search HTTP status " << s_resp.status_code << "\n";
      }
      continue;
    }

    // Detect non-JSON / anti-bot HTML without bypassing any challenge
    std::string trimmed_body = text_utils::trim(s_resp.body);
    if (trimmed_body.empty() || (trimmed_body.front() != '{' && trimmed_body.front() != '[')) {
      if (verbose) {
        std::cerr << "[genius] Returned non-JSON response (possibly gated or anti-bot protected); skipping\n";
      }
      res.error = "Genius returned non-JSON response";
      return res;
    }

    try {
      auto j = nlohmann::json::parse(trimmed_body);
      std::vector<GeniusVersion> hits;

      if (j.contains("response") && j["response"].is_object()) {
        const auto& r = j["response"];
        if (r.contains("sections") && r["sections"].is_array() && !r["sections"].empty()) {
          const auto& sec0 = r["sections"][0];
          if (sec0.contains("hits") && sec0["hits"].is_array()) {
            for (const auto& h : sec0["hits"]) {
              if (h.contains("result") && h["result"].is_object()) {
                std::string ft = h["result"].value("full_title", h["result"].value("title", ""));
                std::string hu = h["result"].value("url", "");
                if (!hu.empty()) hits.push_back({ft, hu});
              }
            }
          }
        } else if (r.contains("hits") && r["hits"].is_array()) {
          for (const auto& h : r["hits"]) {
            if (h.contains("result") && h["result"].is_object()) {
              std::string ft = h["result"].value("full_title", h["result"].value("title", ""));
              std::string hu = h["result"].value("url", "");
              if (!hu.empty()) hits.push_back({ft, hu});
            }
          }
        }
      }

      if (hits.empty()) continue;

      size_t idx = (version_index >= 0 && static_cast<size_t>(version_index) < hits.size())
                       ? static_cast<size_t>(version_index)
                       : 0;
      if (verbose) std::cerr << "[genius] GET " << hits[idx].url << "\n";
      HttpResponse page_resp = http.get(hits[idx].url, {
          {"User-Agent", ua},
          {"Accept", "text/html,application/xhtml+xml"},
      });
      if (!page_resp.ok()) continue;

      std::string html_out;
      std::string plain = extractGeniusHtmlLyrics(page_resp.body, selector_attr, selector_val, html_out);
      if (!plain.empty()) {
        versions = std::move(hits);
        chosen_plain = std::move(plain);
        chosen_html = std::move(html_out);
        break;
      }
    } catch (const std::exception& ex) {
      if (verbose) std::cerr << "[genius] Parse error: " << ex.what() << "\n";
    }
  }

  if (chosen_plain.empty()) {
    res.error = "No lyrics";
    return res;
  }

  res.genius_versions = std::move(versions);
  res.genius_html = std::move(chosen_html);
  res.genius_text = chosen_plain;

  std::istringstream iss(chosen_plain);
  std::string line;
  while (std::getline(iss, line)) {
    LyricLine ul;
    ul.text = line;
    res.unsynced.push_back(std::move(ul));
  }
  return res;
}

}  // namespace lyrics_pot
