#include "lyrics_pot/lyricsfile_codec.hpp"

#include "lyrics_pot/text_utils.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace lyrics_pot::lyricsfile_codec {

namespace {

constexpr size_t kMaxBytes = 1048576;
constexpr size_t kMaxWords = 50000;

struct RawWord {
  std::string text;
  int64_t start_ms = 0;
  std::optional<int64_t> end_ms;
};

struct RawLine {
  std::string text;
  int64_t start_ms = 0;
  std::optional<int64_t> end_ms;
  std::string performer;
  std::vector<RawWord> words;
};

int64_t requireNonNegativeInt(const YAML::Node& node, const char* field_name) {
  if (!node || !node.IsScalar()) {
    throw std::runtime_error(std::string("Invalid Lyricsfile ") + field_name);
  }
  int64_t val = node.as<int64_t>();
  if (val < 0) {
    throw std::runtime_error(std::string("Negative Lyricsfile ") + field_name);
  }
  return val;
}

}  // namespace

LyricsResult parseYaml(const std::string& yaml_text, int64_t fallback_duration_ms) {
  LyricsResult res;
  if (yaml_text.empty() || yaml_text.size() > kMaxBytes) {
    res.error = "Invalid Lyricsfile size";
    return res;
  }

  try {
    YAML::Node data = YAML::Load(yaml_text);
    if (!data || !data.IsMap()) {
      res.error = "Invalid Lyricsfile root";
      return res;
    }

    if (!data["version"] || data["version"].as<std::string>() != "1.0") {
      res.error = "Unsupported Lyricsfile version";
      return res;
    }

    const YAML::Node meta = data["metadata"];
    if (!meta || !meta.IsMap() || !meta["title"] || !meta["artist"]) {
      res.error = "Invalid Lyricsfile metadata";
      return res;
    }

    res.resolved_title = meta["title"].as<std::string>();
    res.resolved_artist = meta["artist"].as<std::string>();
    if (meta["album"] && meta["album"].IsScalar()) {
      res.resolved_album = meta["album"].as<std::string>();
    }
    if (meta["language"] && meta["language"].IsScalar()) {
      res.language = meta["language"].as<std::string>();
    }

    int64_t meta_duration_ms = 0;
    if (meta["duration_ms"] && !meta["duration_ms"].IsNull()) {
      meta_duration_ms = requireNonNegativeInt(meta["duration_ms"], "duration_ms");
      res.resolved_duration_ms = meta_duration_ms;
    }

    bool instrumental = false;
    if (meta["instrumental"] && !meta["instrumental"].IsNull()) {
      instrumental = meta["instrumental"].as<bool>();
    }
    res.instrumental = instrumental;

    const YAML::Node lines_node = data["lines"];
    const YAML::Node plain_node = data["plain"];

    if (instrumental) {
      if ((lines_node && lines_node.IsSequence() && lines_node.size() > 0) ||
          (plain_node && plain_node.IsScalar() && !plain_node.as<std::string>().empty())) {
        res.error = "Instrumental Lyricsfile contains lyrics";
        return res;
      }
      LyricLine inst;
      inst.start_ms = 0;
      inst.text = "♪ Instrumental ♪";
      res.synced.push_back(inst);
      res.unsynced.push_back(inst);
      return res;
    }

    std::vector<RawLine> parsed_lines;
    size_t word_count = 0;

    if (lines_node && !lines_node.IsNull()) {
      if (!lines_node.IsSequence()) {
        res.error = "Invalid Lyricsfile lines";
        return res;
      }
      for (const YAML::Node& item : lines_node) {
        if (!item.IsMap() || !item["text"] || !item["start_ms"]) {
          throw std::runtime_error("Invalid Lyricsfile line");
        }
        RawLine rl;
        rl.text = item["text"].as<std::string>();
        rl.start_ms = requireNonNegativeInt(item["start_ms"], "line.start_ms");
        if (item["end_ms"] && !item["end_ms"].IsNull()) {
          int64_t e = requireNonNegativeInt(item["end_ms"], "line.end_ms");
          if (e < rl.start_ms) {
            throw std::runtime_error("Invalid Lyricsfile line end_ms");
          }
          rl.end_ms = e;
        }
        if (item["performer"] && item["performer"].IsScalar()) {
          rl.performer = item["performer"].as<std::string>();
        }

        const YAML::Node words_node = item["words"];
        if (words_node && !words_node.IsNull()) {
          if (!words_node.IsSequence()) {
            throw std::runtime_error("Invalid Lyricsfile words");
          }
          word_count += words_node.size();
          if (word_count > kMaxWords) {
            throw std::runtime_error("Lyricsfile has too many words");
          }
          std::vector<RawWord> raw_words;
          raw_words.reserve(words_node.size());
          for (const YAML::Node& w : words_node) {
            if (!w.IsMap() || !w["text"] || !w["start_ms"]) {
              throw std::runtime_error("Invalid Lyricsfile word");
            }
            RawWord rw;
            rw.text = w["text"].as<std::string>();
            rw.start_ms = requireNonNegativeInt(w["start_ms"], "word.start_ms");
            if (w["end_ms"] && !w["end_ms"].IsNull()) {
              int64_t we = requireNonNegativeInt(w["end_ms"], "word.end_ms");
              if (we < rw.start_ms) {
                throw std::runtime_error("Invalid Lyricsfile word end_ms");
              }
              rw.end_ms = we;
            }
            raw_words.push_back(std::move(rw));
          }

          std::stable_sort(raw_words.begin(), raw_words.end(),
                           [](const RawWord& a, const RawWord& b) {
                             return a.start_ms < b.start_ms;
                           });

          std::string joined;
          for (const auto& rw : raw_words) {
            joined += rw.text;
          }
          if (joined == rl.text || text_utils::trim(joined) == text_utils::trim(rl.text)) {
            rl.words = std::move(raw_words);
          }
        }
        parsed_lines.push_back(std::move(rl));
      }

      std::stable_sort(parsed_lines.begin(), parsed_lines.end(),
                       [](const RawLine& a, const RawLine& b) {
                         return a.start_ms < b.start_ms;
                       });
    }

    for (const auto& rl : parsed_lines) {
      LyricLine s;
      s.start_ms = rl.start_ms;
      s.end_ms = rl.end_ms;
      std::string trimmed_text = text_utils::trim(rl.text);
      s.text = trimmed_text.empty() ? "♪" : trimmed_text;
      s.performer = rl.performer;
      res.synced.push_back(std::move(s));
    }

    if (plain_node && plain_node.IsScalar()) {
      std::string plain_str = text_utils::replaceAll(plain_node.as<std::string>(), "\r\n", "\n");
      if (!plain_str.empty() && plain_str.back() == '\n') {
        plain_str.pop_back();
      }
      size_t start = 0;
      while (true) {
        size_t nl = plain_str.find('\n', start);
        std::string segment = (nl == std::string::npos) ? plain_str.substr(start) : plain_str.substr(start, nl - start);
        LyricLine u;
        u.text = segment;
        res.unsynced.push_back(std::move(u));
        if (nl == std::string::npos) break;
        start = nl + 1;
      }
    } else if (!res.synced.empty()) {
      for (const auto& s : res.synced) {
        LyricLine u;
        u.text = s.text;
        u.performer = s.performer;
        res.unsynced.push_back(std::move(u));
      }
    }

    bool any_words = std::any_of(parsed_lines.begin(), parsed_lines.end(),
                                 [](const RawLine& l) { return !l.words.empty(); });
    if (any_words) {
      for (const auto& rl : parsed_lines) {
        std::vector<RawWord> words = rl.words;
        if (words.empty()) {
          words.push_back({rl.text, rl.start_ms, rl.end_ms});
        }
        const auto& last_word = words.back();
        int64_t latest_word_end = rl.start_ms;
        for (const auto& w : words) {
          latest_word_end = std::max(latest_word_end, w.end_ms.value_or(w.start_ms));
        }

        int64_t fallback_dur = (meta_duration_ms > 0) ? meta_duration_ms : fallback_duration_ms;
        int64_t line_end = rl.end_ms.value_or(
            std::max(latest_word_end,
                     last_word.end_ms.value_or(std::max(last_word.start_ms + 1000, fallback_dur))));

        LyricLine kl;
        kl.start_ms = rl.start_ms;
        kl.end_ms = line_end;
        std::string trimmed_text = text_utils::trim(rl.text);
        kl.text = trimmed_text.empty() ? "♪" : trimmed_text;
        kl.performer = rl.performer;

        for (size_t i = 0; i < words.size(); ++i) {
          int64_t next_start_or_end = (i + 1 < words.size()) ? words[i + 1].start_ms : line_end;
          int64_t word_end = words[i].end_ms.value_or(std::max(words[i].start_ms, next_start_or_end));
          kl.words.push_back({words[i].text,
                              words[i].start_ms,
                              word_end,
                              std::max<int64_t>(0, word_end - words[i].start_ms),
                              false});
        }
        res.karaoke.push_back(std::move(kl));
      }
    }

    res.raw_lyricsfile = yaml_text;
  } catch (const std::exception& ex) {
    res = LyricsResult{};
    res.error = ex.what();
  }
  return res;
}

std::string serializeYaml(const LyricsResult& result, const TrackInfo& track) {
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "version" << YAML::Value << "1.0";

  out << YAML::Key << "metadata" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "title" << YAML::Value
      << (!result.resolved_title.empty() ? result.resolved_title : track.title);
  out << YAML::Key << "artist" << YAML::Value
      << (!result.resolved_artist.empty() ? result.resolved_artist : track.artist);
  const std::string& album = !result.resolved_album.empty() ? result.resolved_album : track.album;
  if (!album.empty()) {
    out << YAML::Key << "album" << YAML::Value << album;
  }
  const int64_t dur = result.resolved_duration_ms > 0 ? result.resolved_duration_ms : track.duration_ms;
  if (dur > 0) {
    out << YAML::Key << "duration_ms" << YAML::Value << dur;
  }
  if (!result.language.empty()) {
    out << YAML::Key << "language" << YAML::Value << result.language;
  }
  if (result.instrumental) {
    out << YAML::Key << "instrumental" << YAML::Value << true;
  }
  out << YAML::EndMap;

  if (!result.instrumental) {
    const std::vector<LyricLine>* lines = nullptr;
    if (result.hasKaraoke()) {
      lines = &result.karaoke;
    } else if (result.hasSynced()) {
      lines = &result.synced;
    }

    if (lines && !lines->empty()) {
      out << YAML::Key << "lines" << YAML::Value << YAML::BeginSeq;
      for (const auto& line : *lines) {
        out << YAML::BeginMap;
        out << YAML::Key << "text" << YAML::Value << line.text;
        out << YAML::Key << "start_ms" << YAML::Value << line.start_ms;
        if (line.end_ms.has_value()) {
          out << YAML::Key << "end_ms" << YAML::Value << *line.end_ms;
        }
        if (!line.performer.empty()) {
          out << YAML::Key << "performer" << YAML::Value << line.performer;
        }
        if (!line.words.empty()) {
          out << YAML::Key << "words" << YAML::Value << YAML::BeginSeq;
          for (const auto& w : line.words) {
            out << YAML::BeginMap;
            out << YAML::Key << "text" << YAML::Value << w.word;
            out << YAML::Key << "start_ms" << YAML::Value << w.start_ms;
            out << YAML::Key << "end_ms" << YAML::Value << w.end_ms;
            out << YAML::EndMap;
          }
          out << YAML::EndSeq;
        }
        out << YAML::EndMap;
      }
      out << YAML::EndSeq;
    } else if (result.hasUnsynced()) {
      std::string plain;
      for (size_t i = 0; i < result.unsynced.size(); ++i) {
        if (i > 0) plain += "\n";
        plain += result.unsynced[i].text;
      }
      out << YAML::Key << "plain" << YAML::Value << plain;
    }
  }

  out << YAML::EndMap;
  std::string yaml_str = out.c_str();
  if (!yaml_str.empty() && yaml_str.back() != '\n') {
    yaml_str.push_back('\n');
  }
  return yaml_str;
}

}  // namespace lyrics_pot::lyricsfile_codec
