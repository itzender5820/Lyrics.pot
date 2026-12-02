#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

namespace lyrics_pot {

/**
 * Loads configuration from a .env file on the fly and supports mtime-based hot reload.
 */
class EnvConfig {
 public:
  EnvConfig() = default;

  /**
   * Resolves .env path (explicit path -> LYRICS_POT_ENV -> ./.env -> <exe_dir>/.env -> ~/.config/lyrics-pot/.env)
   * and loads all key=value pairs. Missing .env is non-fatal (uses defaults + process env).
   */
  bool load(const std::string& explicit_path = "");

  /**
   * Re-reads the active .env file if its modification timestamp or size changed on disk.
   * Returns true if the file was reloaded.
   */
  bool reloadIfChanged();

  /**
   * Parses raw .env content directly (useful for tests or embedded configs).
   */
  void loadFromString(const std::string& content);

  std::string getString(const std::string& key, const std::string& default_val = "") const;
  bool getBool(const std::string& key, bool default_val = false) const;
  int64_t getInt64(const std::string& key, int64_t default_val = 0) const;
  int getInt(const std::string& key, int default_val = 0) const;
  std::vector<std::string> getList(const std::string& key, const std::string& default_csv = "") const;

  bool hasKey(const std::string& key) const;
  const std::string& loadedPath() const { return env_path_; }
  bool fileFound() const { return file_found_; }

  static std::string resolveEnvFilePath(const std::string& explicit_path);

 private:
  std::string env_path_;
  bool file_found_ = false;
  std::time_t last_mtime_ = 0;
  std::uint64_t last_size_ = 0;
  std::unordered_map<std::string, std::string> values_;

  void parseContent(const std::string& content);
  std::string expandVariables(const std::string& raw) const;
};

}  // namespace lyrics_pot
