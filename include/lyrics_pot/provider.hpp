#pragma once

#include "lyrics_pot/env_config.hpp"
#include "lyrics_pot/http_client.hpp"
#include "lyrics_pot/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace lyrics_pot {

class ILyricsProvider {
 public:
  virtual ~ILyricsProvider() = default;

  virtual std::string id() const = 0;
  virtual std::string displayName() const = 0;
  virtual bool isEnabled(const EnvConfig& cfg) const = 0;
  virtual std::vector<LyricMode> supportedModes() const = 0;

  virtual LyricsResult fetch(const TrackInfo& track,
                             const EnvConfig& cfg,
                             const HttpClient& http,
                             bool want_enhanced,
                             bool verbose) const = 0;
};

class ProviderEngine {
 public:
  ProviderEngine();

  LyricsResult resolve(const QueryOptions& options,
                       const EnvConfig& cfg,
                       const HttpClient& http) const;

  const std::vector<std::unique_ptr<ILyricsProvider>>& providers() const { return providers_; }

 private:
  std::vector<std::unique_ptr<ILyricsProvider>> providers_;

  const ILyricsProvider* findProvider(const std::string& id) const;
};

}  // namespace lyrics_pot
