#pragma once

#include "lyrics_pot/provider.hpp"

namespace lyrics_pot {

class LrcRedProvider : public ILyricsProvider {
 public:
  std::string id() const override { return "lrcred"; }
  std::string displayName() const override { return "lrc.red"; }
  bool isEnabled(const EnvConfig& cfg) const override;
  std::vector<LyricMode> supportedModes() const override {
    return {LyricMode::Karaoke, LyricMode::Synced, LyricMode::Unsynced};
  }
  LyricsResult fetch(const TrackInfo& track,
                     const EnvConfig& cfg,
                     const HttpClient& http,
                     bool want_enhanced,
                     bool verbose) const override;
};

}  // namespace lyrics_pot
