#pragma once

#include "lyrics_pot/provider.hpp"

namespace lyrics_pot {

class LocalProvider : public ILyricsProvider {
 public:
  std::string id() const override { return "local"; }
  std::string displayName() const override { return "local"; }
  bool isEnabled(const EnvConfig& cfg) const override;
  std::vector<LyricMode> supportedModes() const override {
    return {LyricMode::Karaoke, LyricMode::Synced, LyricMode::Unsynced};
  }
  LyricsResult fetch(const TrackInfo& track,
                     const EnvConfig& cfg,
                     const HttpClient& http,
                     bool want_enhanced,
                     bool verbose) const override;

  static bool saveToCache(const TrackInfo& track,
                          const LyricsResult& result,
                          const EnvConfig& cfg);
};

}  // namespace lyrics_pot
