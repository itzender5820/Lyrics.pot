#include "lyrics_pot/http_client.hpp"

#include "lyrics_pot/env_config.hpp"

#include <algorithm>
#include <cctype>
#include <curl/curl.h>
#include <mutex>
#include <sstream>

namespace lyrics_pot {

namespace {

std::once_flag g_curl_init_flag;

void ensureCurlInitialized() {
  std::call_once(g_curl_init_flag, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t writeBodyCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
  auto* out = static_cast<std::string*>(userdata);
  const size_t total = size * nmemb;
  out->append(ptr, total);
  return total;
}

size_t writeHeaderCallback(char* buffer, size_t size, size_t nitems, void* userdata) {
  auto* headers = static_cast<std::map<std::string, std::string>*>(userdata);
  const size_t total = size * nitems;
  std::string line(buffer, total);
  size_t colon = line.find(':');
  if (colon != std::string::npos) {
    std::string key = line.substr(0, colon);
    std::string val = line.substr(colon + 1);
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) {
      val.erase(val.begin());
    }
    while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ')) {
      val.pop_back();
    }
    (*headers)[key] = val;
  }
  return total;
}

std::string trimHeaderToken(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

}  // namespace

void HttpClient::configure(const EnvConfig& cfg) {
  timeout_ms_ = cfg.getInt64("HTTP_TIMEOUT_MS", 10000);
  connect_timeout_ms_ = cfg.getInt64("HTTP_CONNECT_TIMEOUT_MS", 5000);
  follow_redirects_ = cfg.getBool("HTTP_FOLLOW_REDIRECTS", true);
  proxy_ = cfg.getString("HTTP_PROXY", "");
  default_user_agent_ = cfg.getString("HTTP_USER_AGENT", "lyrics-pot/1.0");
}

HttpResponse HttpClient::get(const std::string& url,
                             const std::vector<std::pair<std::string, std::string>>& headers) const {
  ensureCurlInitialized();
  HttpResponse resp;

  CURL* curl = curl_easy_init();
  if (!curl) {
    resp.error = "Failed to initialize libcurl handle";
    return resp;
  }

  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeBodyCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
  curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, writeHeaderCallback);
  curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.headers);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms_));
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(connect_timeout_ms_));
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, follow_redirects_ ? 1L : 0L);
  curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

  if (!proxy_.empty()) {
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy_.c_str());
  }

  bool has_user_agent = false;
  struct curl_slist* header_list = nullptr;
  for (const auto& [k, v] : headers) {
    std::string kl = k;
    std::transform(kl.begin(), kl.end(), kl.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    if (kl == "user-agent") {
      has_user_agent = true;
    }
    std::string line = k + ": " + v;
    header_list = curl_slist_append(header_list, line.c_str());
  }
  if (!has_user_agent && !default_user_agent_.empty()) {
    std::string ua = "User-Agent: " + default_user_agent_;
    header_list = curl_slist_append(header_list, ua.c_str());
  }
  if (header_list) {
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
  }

  CURLcode res = curl_easy_perform(curl);
  if (res != CURLE_OK) {
    resp.error = curl_easy_strerror(res);
  } else {
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status_code);
  }

  if (header_list) {
    curl_slist_free_all(header_list);
  }
  curl_easy_cleanup(curl);
  return resp;
}

std::string HttpClient::urlEncode(const std::string& value) {
  ensureCurlInitialized();
  CURL* curl = curl_easy_init();
  if (!curl) {
    return value;
  }
  char* escaped = curl_easy_escape(curl, value.c_str(), static_cast<int>(value.size()));
  std::string out = escaped ? std::string(escaped) : value;
  if (escaped) {
    curl_free(escaped);
  }
  curl_easy_cleanup(curl);
  return out;
}

std::vector<std::pair<std::string, std::string>> HttpClient::parseHeaderList(const std::string& raw) {
  std::vector<std::pair<std::string, std::string>> out;
  if (raw.empty()) {
    return out;
  }
  // Support semicolon or newline separated "Key: Value" entries.
  std::string normalized = raw;
  std::replace(normalized.begin(), normalized.end(), ';', '\n');
  std::istringstream ss(normalized);
  std::string line;
  while (std::getline(ss, line)) {
    std::string t = trimHeaderToken(line);
    if (t.empty()) continue;
    size_t colon = t.find(':');
    if (colon == std::string::npos) continue;
    std::string k = trimHeaderToken(t.substr(0, colon));
    std::string v = trimHeaderToken(t.substr(colon + 1));
    if (!k.empty()) {
      out.emplace_back(std::move(k), std::move(v));
    }
  }
  return out;
}

}  // namespace lyrics_pot
