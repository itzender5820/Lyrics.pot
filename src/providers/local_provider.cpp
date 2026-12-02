#include "lyrics_pot/providers/local_provider.hpp"

#include "lyrics_pot/json_codec.hpp"
#include "lyrics_pot/lrc_codec.hpp"
#include "lyrics_pot/lyricsfile_codec.hpp"
#include "lyrics_pot/text_utils.hpp"
#include "lyrics_pot/ttml_codec.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;

namespace lyrics_pot {

namespace {

std::string readWholeFile(const fs::path& p) {
  std::ifstream in(p);
  if (!in.is_open()) return "";
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::vector<std::string> candidateBaseNames(const TrackInfo& track) {
  std::vector<std::string> bases;
  if (!track.artist.empty() && !track.title.empty()) {
    bases.push_back(text_utils::sanitizeFilename(track.artist + " - " + track.title));
  }
  if (!track.title.empty()) {
    bases.push_back(text_utils::sanitizeFilename(track.title));
  }
  if (!track.isrc.empty()) {
    bases.push_back("isrc_" + text_utils::sanitizeFilename(text_utils::toUpperAscii(track.isrc)));
  }
  if (!track.uri.empty()) {
    bases.push_back(text_utils::sanitizeFilename(track.uri));
  }
  return bases;
}

}  // namespace

bool LocalProvider::isEnabled(const EnvConfig& cfg) const {
  return cfg.getBool("PROVIDER_LOCAL_ENABLED", true);
}

LyricsResult LocalProvider::fetch(const TrackInfo& track,
                                  const EnvConfig& cfg,
                                  const HttpClient& /*http*/,
                                  bool /*want_enhanced*/,
                                  bool verbose) const {
  LyricsResult res;
  res.uri = track.uri;
  res.provider = "local";
  res.error = "No lyrics";

  const std::string cache_dir = cfg.getString("LOCAL_CACHE_DIR", ".cache/lyrics");
  if (cache_dir.empty() || !fs::exists(cache_dir)) {
    return res;
  }

  for (const auto& base : candidateBaseNames(track)) {
    if (base.empty()) continue;

    fs::path json_path = fs::path(cache_dir) / (base + ".json");
    if (fs::exists(json_path)) {
      if (verbose) std::cerr << "[local] Hit " << json_path << "\n";
      auto loaded = json_codec::deserialize(readWholeFile(json_path));
      if (loaded.error.empty() && loaded.hasAny()) {
        if (loaded.provider.empty()) loaded.provider = "local";
        return loaded;
      }
    }

    fs::path ttml_path = fs::path(cache_dir) / (base + ".ttml");
    if (fs::exists(ttml_path)) {
      if (verbose) std::cerr << "[local] Hit " << ttml_path << "\n";
      std::string content = readWholeFile(ttml_path);
      auto parsed = ttml_codec::parse(content, track.duration_ms);
      LyricsResult r;
      r.uri = track.uri;
      r.provider = "local";
      r.karaoke = std::move(parsed.karaoke);
      r.synced = std::move(parsed.synced);
      r.unsynced = std::move(parsed.unsynced);
      r.language = std::move(parsed.language);
      r.raw_ttml = std::move(content);
      if (r.hasAny()) return r;
    }

    for (const char* ext : {".lyricsfile.yaml", ".yaml", ".yml"}) {
      fs::path yaml_path = fs::path(cache_dir) / (base + ext);
      if (fs::exists(yaml_path)) {
        if (verbose) std::cerr << "[local] Hit " << yaml_path << "\n";
        auto parsed = lyricsfile_codec::parseYaml(readWholeFile(yaml_path), track.duration_ms);
        if (parsed.error.empty() && parsed.hasAny()) {
          parsed.provider = "local";
          parsed.uri = track.uri;
          return parsed;
        }
      }
    }

    for (const char* ext : {".lrc", ".txt"}) {
      fs::path lrc_path = fs::path(cache_dir) / (base + ext);
      if (fs::exists(lrc_path)) {
        if (verbose) std::cerr << "[local] Hit " << lrc_path << "\n";
        std::string content = readWholeFile(lrc_path);
        auto parsed = lrc_codec::parse(content, track.duration_ms);
        LyricsResult r;
        r.uri = track.uri;
        r.provider = "local";
        r.karaoke = std::move(parsed.karaoke);
        r.synced = std::move(parsed.synced);
        r.unsynced = std::move(parsed.unsynced);
        r.raw_lrc = std::move(content);
        if (r.hasAny()) return r;
      }
    }
  }

  return res;
}

bool LocalProvider::saveToCache(const TrackInfo& track,
                                const LyricsResult& result,
                                const EnvConfig& cfg) {
  const std::string cache_dir = cfg.getString("LOCAL_CACHE_DIR", ".cache/lyrics");
  if (cache_dir.empty()) return false;

  std::error_code ec;
  fs::create_directories(cache_dir, ec);
  if (ec) return false;

  auto bases = candidateBaseNames(track);
  if (bases.empty()) return false;

  fs::path out_path = fs::path(cache_dir) / (bases.front() + ".json");
  std::ofstream out(out_path);
  if (!out.is_open()) return false;

  out << json_codec::serialize(result, track, 2);
  return out.good();
}

}  // namespace lyrics_pot
