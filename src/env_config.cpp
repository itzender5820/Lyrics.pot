#include "lyrics_pot/env_config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace lyrics_pot {

namespace {

std::string trimCopy(const std::string& s) {
  size_t start = 0;
  while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
    ++start;
  }
  size_t end = s.size();
  while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
    --end;
  }
  return s.substr(start, end - start);
}

std::string toLowerCopy(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

std::string executableDir() {
  char buf[4096];
  ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (len <= 0) {
    return "";
  }
  buf[len] = '\0';
  return fs::path(buf).parent_path().string();
}

bool statFile(const std::string& path, std::time_t& mtime, std::uint64_t& size) {
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0) {
    return false;
  }
  mtime = st.st_mtime;
  size = static_cast<std::uint64_t>(st.st_size);
  return true;
}

}  // namespace

std::string EnvConfig::resolveEnvFilePath(const std::string& explicit_path) {
  if (!explicit_path.empty()) {
    return explicit_path;
  }
  if (const char* env_override = std::getenv("LYRICS_POT_ENV"); env_override && *env_override) {
    if (fs::exists(env_override)) {
      return env_override;
    }
  }
  if (fs::exists(".env")) {
    return ".env";
  }
  const std::string exe_dir = executableDir();
  if (!exe_dir.empty()) {
    const fs::path exe_env = fs::path(exe_dir) / ".env";
    if (fs::exists(exe_env)) {
      return exe_env.string();
    }
    const fs::path parent_env = fs::path(exe_dir).parent_path() / ".env";
    if (fs::exists(parent_env)) {
      return parent_env.string();
    }
  }
  if (const char* home = std::getenv("HOME"); home && *home) {
    const fs::path cfg_env = fs::path(home) / ".config" / "lyrics-pot" / ".env";
    if (fs::exists(cfg_env)) {
      return cfg_env.string();
    }
  }
  return "";
}

bool EnvConfig::load(const std::string& explicit_path) {
  values_.clear();
  file_found_ = false;
  last_mtime_ = 0;
  last_size_ = 0;

  env_path_ = resolveEnvFilePath(explicit_path);
  if (env_path_.empty()) {
    return false;
  }

  std::ifstream in(env_path_);
  if (!in.is_open()) {
    return false;
  }

  std::ostringstream ss;
  ss << in.rdbuf();
  parseContent(ss.str());
  file_found_ = true;
  statFile(env_path_, last_mtime_, last_size_);
  return true;
}

bool EnvConfig::reloadIfChanged() {
  if (env_path_.empty()) {
    std::string discovered = resolveEnvFilePath("");
    if (discovered.empty()) {
      return false;
    }
    return load(discovered);
  }

  std::time_t current_mtime = 0;
  std::uint64_t current_size = 0;
  if (!statFile(env_path_, current_mtime, current_size)) {
    return false;
  }
  if (file_found_ && current_mtime == last_mtime_ && current_size == last_size_) {
    return false;
  }
  return load(env_path_);
}

void EnvConfig::loadFromString(const std::string& content) {
  values_.clear();
  env_path_.clear();
  file_found_ = true;
  parseContent(content);
}

std::string EnvConfig::expandVariables(const std::string& raw) const {
  std::string out;
  out.reserve(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] == '$' && i + 1 < raw.size() && raw[i + 1] == '{') {
      size_t close = raw.find('}', i + 2);
      if (close != std::string::npos) {
        std::string var_name = raw.substr(i + 2, close - (i + 2));
        auto it = values_.find(var_name);
        if (it != values_.end()) {
          out += it->second;
        } else if (const char* sys_val = std::getenv(var_name.c_str())) {
          out += sys_val;
        }
        i = close;
        continue;
      }
    }
    out.push_back(raw[i]);
  }
  return out;
}

void EnvConfig::parseContent(const std::string& content) {
  std::istringstream stream(content);
  std::string line;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::string trimmed = trimCopy(line);
    if (trimmed.empty() || trimmed[0] == '#') {
      continue;
    }
    if (trimmed.rfind("export ", 0) == 0 || trimmed.rfind("export\t", 0) == 0) {
      trimmed = trimCopy(trimmed.substr(6));
    }

    size_t eq_pos = trimmed.find('=');
    if (eq_pos == std::string::npos) {
      continue;
    }

    std::string key = trimCopy(trimmed.substr(0, eq_pos));
    if (key.empty()) {
      continue;
    }

    std::string val_raw = trimCopy(trimmed.substr(eq_pos + 1));
    std::string parsed_val;

    if (!val_raw.empty() && (val_raw.front() == '"' || val_raw.front() == '\'')) {
      char quote = val_raw.front();
      bool closed = false;
      for (size_t i = 1; i < val_raw.size(); ++i) {
        char ch = val_raw[i];
        if (quote == '"' && ch == '\\' && i + 1 < val_raw.size()) {
          char next = val_raw[++i];
          switch (next) {
            case 'n': parsed_val.push_back('\n'); break;
            case 'r': parsed_val.push_back('\r'); break;
            case 't': parsed_val.push_back('\t'); break;
            case '"': parsed_val.push_back('"'); break;
            case '\\': parsed_val.push_back('\\'); break;
            default: parsed_val.push_back(next); break;
          }
          continue;
        }
        if (ch == quote) {
          closed = true;
          break;
        }
        parsed_val.push_back(ch);
      }
      if (!closed) {
        parsed_val = val_raw.substr(1);
      }
      if (quote == '"') {
        parsed_val = expandVariables(parsed_val);
      }
    } else {
      // Strip inline comment preceded by whitespace when unquoted.
      size_t comment_pos = std::string::npos;
      for (size_t i = 0; i < val_raw.size(); ++i) {
        if (val_raw[i] == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(val_raw[i - 1])))) {
          comment_pos = i;
          break;
        }
      }
      if (comment_pos != std::string::npos) {
        val_raw = val_raw.substr(0, comment_pos);
      }
      parsed_val = expandVariables(trimCopy(val_raw));
    }

    values_[key] = parsed_val;
  }
}

bool EnvConfig::hasKey(const std::string& key) const {
  if (values_.find(key) != values_.end()) {
    return true;
  }
  return std::getenv(key.c_str()) != nullptr;
}

std::string EnvConfig::getString(const std::string& key, const std::string& default_val) const {
  auto it = values_.find(key);
  if (it != values_.end()) {
    if (!it->second.empty()) {
      return it->second;
    }
    // If .env explicitly sets empty, check process env only for HTTP_PROXY-like optional vars or return empty.
    if (const char* sys_val = std::getenv(key.c_str()); sys_val && *sys_val) {
      return sys_val;
    }
    return it->second;
  }
  if (const char* sys_val = std::getenv(key.c_str()); sys_val != nullptr) {
    return sys_val;
  }
  return default_val;
}

bool EnvConfig::getBool(const std::string& key, bool default_val) const {
  if (!hasKey(key)) {
    return default_val;
  }
  const std::string val = toLowerCopy(trimCopy(getString(key, "")));
  if (val.empty()) {
    return default_val;
  }
  if (val == "true" || val == "1" || val == "yes" || val == "on") {
    return true;
  }
  if (val == "false" || val == "0" || val == "no" || val == "off") {
    return false;
  }
  return default_val;
}

int64_t EnvConfig::getInt64(const std::string& key, int64_t default_val) const {
  if (!hasKey(key)) {
    return default_val;
  }
  const std::string val = trimCopy(getString(key, ""));
  if (val.empty()) {
    return default_val;
  }
  try {
    size_t idx = 0;
    long long parsed = std::stoll(val, &idx);
    if (idx == 0) {
      return default_val;
    }
    return static_cast<int64_t>(parsed);
  } catch (...) {
    return default_val;
  }
}

int EnvConfig::getInt(const std::string& key, int default_val) const {
  return static_cast<int>(getInt64(key, default_val));
}

std::vector<std::string> EnvConfig::getList(const std::string& key, const std::string& default_csv) const {
  const std::string raw = getString(key, default_csv);
  std::vector<std::string> items;
  std::istringstream ss(raw);
  std::string item;
  while (std::getline(ss, item, ',')) {
    std::string trimmed = trimCopy(item);
    if (!trimmed.empty()) {
      items.push_back(trimmed);
    }
  }
  return items;
}

}  // namespace lyrics_pot
