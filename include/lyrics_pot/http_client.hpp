#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace lyrics_pot {

class EnvConfig;

struct HttpResponse {
  long status_code = 0;
  std::string body;
  std::map<std::string, std::string> headers;
  std::string error;

  bool ok() const { return error.empty() && status_code >= 200 && status_code < 300; }
};

class HttpClient {
 public:
  HttpClient() = default;

  void configure(const EnvConfig& cfg);

  HttpResponse get(const std::string& url,
                   const std::vector<std::pair<std::string, std::string>>& headers = {}) const;

  static std::string urlEncode(const std::string& value);
  static std::vector<std::pair<std::string, std::string>> parseHeaderList(const std::string& raw);

 private:
  int64_t timeout_ms_ = 10000;
  int64_t connect_timeout_ms_ = 5000;
  bool follow_redirects_ = true;
  std::string proxy_;
  std::string default_user_agent_ = "lyrics-pot/1.0";
};

}  // namespace lyrics_pot
