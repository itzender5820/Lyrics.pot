#include "lyrics_pot/ttml_codec.hpp"

#include "lyrics_pot/env_config.hpp"
#include "lyrics_pot/text_utils.hpp"

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_map>

namespace lyrics_pot::ttml_codec {

namespace {

std::string xmlEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 16);
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

std::string collectPlainText(const pugi::xml_node& node) {
  std::string out;
  for (const pugi::xml_node& child : node.children()) {
    if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
      out += child.value();
    } else if (child.type() == pugi::node_element) {
      std::string name = child.name();
      if (name == "br") {
        out += " ";
        continue;
      }
      // Skip translation spans when collecting primary lyric text
      if (std::string(child.attribute("ttm:role").as_string()) == "x-translation") {
        continue;
      }
      out += collectPlainText(child);
    }
  }
  return out;
}

void collectTimedSpans(const pugi::xml_node& parent,
                       bool in_bg,
                       std::vector<LyricWord>& words,
                       std::string& translation_out) {
  for (const pugi::xml_node& child : parent.children()) {
    if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
      std::string txt = child.value();
      // Preserve whitespace separator between spans by attaching to previous word if non-empty
      if (!txt.empty() && !words.empty()) {
        bool only_space = std::all_of(txt.begin(), txt.end(), [](unsigned char c) {
          return std::isspace(c) != 0;
        });
        if (only_space) {
          if (words.back().word.empty() || !std::isspace(static_cast<unsigned char>(words.back().word.back()))) {
            words.back().word += " ";
          }
        }
      }
      continue;
    }

    if (child.type() != pugi::node_element) continue;

    std::string role = child.attribute("ttm:role").as_string();
    if (role == "x-translation") {
      if (!translation_out.empty()) translation_out += " ";
      translation_out += text_utils::trim(collectPlainText(child));
      continue;
    }

    bool child_bg = in_bg || (role == "x-bg");
    std::string begin_attr = child.attribute("begin").as_string();
    std::string end_attr = child.attribute("end").as_string();
    std::string dur_attr = child.attribute("dur").as_string();

    // Check if this span has child timed spans (e.g., <span ttm:role="x-bg"><span begin=...>...</span></span>)
    bool has_child_spans = false;
    for (const pugi::xml_node& gc : child.children()) {
      if (gc.type() == pugi::node_element && std::string(gc.name()) == "span") {
        has_child_spans = true;
        break;
      }
    }

    if (has_child_spans) {
      collectTimedSpans(child, child_bg, words, translation_out);
      continue;
    }

    if (!begin_attr.empty()) {
      auto start_ms = text_utils::parseTtmlTimestampMs(begin_attr);
      if (start_ms.has_value()) {
        int64_t end_ms = *start_ms;
        if (!end_attr.empty()) {
          if (auto e = text_utils::parseTtmlTimestampMs(end_attr)) {
            end_ms = std::max(*start_ms, *e);
          }
        } else if (!dur_attr.empty()) {
          if (auto d = text_utils::parseTtmlTimestampMs(dur_attr)) {
            end_ms = *start_ms + std::max<int64_t>(0, *d);
          }
        }
        std::string wtext = collectPlainText(child);
        if (!wtext.empty()) {
          words.push_back({wtext, *start_ms, end_ms, end_ms - *start_ms, child_bg});
        }
      }
    } else {
      collectTimedSpans(child, child_bg, words, translation_out);
    }
  }
}

void splitWordWhitespace(const std::string& word,
                         std::string& leading_ws,
                         std::string& core,
                         std::string& trailing_ws) {
  size_t b = 0;
  while (b < word.size() && (word[b] == ' ' || word[b] == '\t')) {
    ++b;
  }
  size_t e = word.size();
  while (e > b && (word[e - 1] == ' ' || word[e - 1] == '\t')) {
    --e;
  }
  leading_ws = word.substr(0, b);
  core = word.substr(b, e - b);
  trailing_ws = word.substr(e);
}

}  // namespace

ParsedTtml parse(const std::string& ttml_xml, int64_t fallback_duration_ms) {
  ParsedTtml out;
  pugi::xml_document doc;
  pugi::xml_parse_result res = doc.load_string(ttml_xml.c_str(), pugi::parse_default | pugi::parse_ws_pcdata);
  if (!res) {
    return out;
  }

  pugi::xml_node tt = doc.child("tt");
  if (!tt) {
    return out;
  }

  out.language = tt.attribute("xml:lang").as_string();
  out.timing_mode = tt.attribute("itunes:timing").as_string();

  std::unordered_map<std::string, std::string> agents;
  for (const pugi::xml_node& agent : tt.child("head").child("metadata").children("ttm:agent")) {
    std::string id = agent.attribute("xml:id").as_string();
    std::string name = text_utils::trim(agent.child("ttm:name").text().as_string());
    if (name.empty()) {
      name = id;
    }
    if (!id.empty()) {
      agents[id] = name;
    }
  }

  pugi::xml_node body = tt.child("body");
  if (!body) {
    return out;
  }

  bool any_karaoke = false;
  auto process_p = [&](const pugi::xml_node& p_node) {
    std::string begin_str = p_node.attribute("begin").as_string();
    std::string end_str = p_node.attribute("end").as_string();
    std::string dur_str = p_node.attribute("dur").as_string();
    std::string agent_id = p_node.attribute("ttm:agent").as_string();

    std::string performer;
    if (!agent_id.empty()) {
      auto it = agents.find(agent_id);
      performer = (it != agents.end()) ? it->second : agent_id;
    }

    auto start_opt = begin_str.empty() ? std::nullopt : text_utils::parseTtmlTimestampMs(begin_str);
    std::optional<int64_t> end_opt;
    if (!end_str.empty()) {
      end_opt = text_utils::parseTtmlTimestampMs(end_str);
    } else if (start_opt.has_value() && !dur_str.empty()) {
      if (auto d = text_utils::parseTtmlTimestampMs(dur_str)) {
        end_opt = *start_opt + *d;
      }
    }

    std::vector<LyricWord> words;
    std::string translation;
    collectTimedSpans(p_node, false, words, translation);

    std::string joined_words;
    for (const auto& w : words) {
      joined_words += w.word;
    }
    std::string plain_line = text_utils::trim(joined_words.empty() ? collectPlainText(p_node) : joined_words);
    if (plain_line.empty()) {
      return;
    }

    if (start_opt.has_value()) {
      LyricLine s_line;
      s_line.start_ms = *start_opt;
      s_line.end_ms = end_opt;
      s_line.text = plain_line;
      s_line.translation_text = translation;
      s_line.performer = performer;
      out.synced.push_back(s_line);

      if (!words.empty()) {
        any_karaoke = true;
        LyricLine k_line;
        k_line.start_ms = *start_opt;
        k_line.end_ms = end_opt.value_or(words.back().end_ms);
        k_line.text = plain_line;
        k_line.translation_text = translation;
        k_line.performer = performer;
        k_line.words = std::move(words);
        out.karaoke.push_back(std::move(k_line));
      }
    }

    LyricLine u_line;
    u_line.text = plain_line;
    u_line.translation_text = translation;
    u_line.performer = performer;
    out.unsynced.push_back(std::move(u_line));
  };

  bool has_divs = false;
  for (const pugi::xml_node& div : body.children("div")) {
    has_divs = true;
    for (const pugi::xml_node& p_node : div.children("p")) {
      process_p(p_node);
    }
  }
  if (!has_divs) {
    for (const pugi::xml_node& p_node : body.children("p")) {
      process_p(p_node);
    }
  }

  if (!any_karaoke) {
    out.karaoke.clear();
  }

  // Ensure line end_ms fallback if needed
  for (size_t i = 0; i < out.synced.size(); ++i) {
    if (!out.synced[i].end_ms.has_value()) {
      if (i + 1 < out.synced.size()) {
        out.synced[i].end_ms = std::max(out.synced[i].start_ms, out.synced[i + 1].start_ms);
      } else if (fallback_duration_ms > out.synced[i].start_ms) {
        out.synced[i].end_ms = fallback_duration_ms;
      }
    }
  }

  return out;
}

std::string serialize(const LyricsResult& result,
                      const TrackInfo& track,
                      const EnvConfig& cfg,
                      bool prefer_enhanced,
                      bool include_translation) {
  const bool include_meta = cfg.getBool("TTML_INCLUDE_METADATA", true);
  const std::string default_lang = cfg.getString("TTML_DEFAULT_LANG", "en");
  const int64_t default_last_dur = cfg.getInt64("TTML_DEFAULT_LINE_DURATION_MS", 5000);
  const std::string trans_mode = text_utils::toLowerAscii(cfg.getString("TRANSLATION_DISPLAY_MODE", "replace"));

  const bool use_word_timing = result.hasKaraoke() && (prefer_enhanced || !result.hasSynced() || true);
  const std::vector<LyricLine>* lines = nullptr;
  bool is_word_timed = false;
  if (use_word_timing && result.hasKaraoke()) {
    lines = &result.karaoke;
    is_word_timed = true;
  } else if (result.hasSynced()) {
    lines = &result.synced;
    is_word_timed = false;
  }

  if (!lines || lines->empty()) {
    return "";
  }

  const std::string lang = !result.language.empty() ? result.language : default_lang;
  const int64_t track_dur = result.resolved_duration_ms > 0 ? result.resolved_duration_ms : track.duration_ms;

  // Compute start/end bounds for lines and body
  struct ResolvedBounds {
    int64_t start_ms = 0;
    int64_t end_ms = 0;
  };
  std::vector<ResolvedBounds> bounds(lines->size());
  for (size_t i = 0; i < lines->size(); ++i) {
    const auto& line = (*lines)[i];
    int64_t start_ms = std::max<int64_t>(0, line.start_ms);
    int64_t end_ms = start_ms;
    if (line.end_ms.has_value() && *line.end_ms >= start_ms) {
      end_ms = *line.end_ms;
    } else if (!line.words.empty()) {
      int64_t max_word_end = start_ms;
      for (const auto& w : line.words) {
        int64_t we = (w.end_ms > 0) ? w.end_ms : (w.start_ms + std::max<int64_t>(0, w.duration_ms));
        max_word_end = std::max(max_word_end, we);
      }
      end_ms = max_word_end;
    } else if (i + 1 < lines->size()) {
      end_ms = std::max(start_ms, (*lines)[i + 1].start_ms);
    } else if (track_dur > start_ms) {
      end_ms = track_dur;
    } else {
      end_ms = start_ms + default_last_dur;
    }
    bounds[i] = {start_ms, std::max(start_ms, end_ms)};
  }

  int64_t div_begin = bounds.front().start_ms;
  int64_t div_end = bounds.back().end_ms;
  for (const auto& b : bounds) {
    div_begin = std::min(div_begin, b.start_ms);
    div_end = std::max(div_end, b.end_ms);
  }
  int64_t body_dur = std::max(track_dur, div_end);

  // Assign agent IDs to performers
  std::unordered_map<std::string, std::string> performer_to_agent;
  std::vector<std::pair<std::string, std::string>> agent_list;
  int agent_counter = 1;
  for (const auto& line : *lines) {
    if (!line.performer.empty() && performer_to_agent.find(line.performer) == performer_to_agent.end()) {
      std::string id = "v" + std::to_string(agent_counter++);
      performer_to_agent[line.performer] = id;
      agent_list.emplace_back(id, line.performer);
    }
  }
  if (agent_list.empty()) {
    agent_list.emplace_back("v1", "");
  }

  std::ostringstream xml;
  xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  xml << "<tt xmlns=\"http://www.w3.org/ns/ttml\""
      << " xmlns:ttm=\"http://www.w3.org/ns/ttml#metadata\""
      << " xmlns:itunes=\"http://music.apple.com/lyric-ttml-internal\""
      << " itunes:timing=\"" << (is_word_timed ? "Word" : "Line") << "\""
      << " xml:lang=\"" << xmlEscape(lang) << "\">\n";

  if (include_meta) {
    xml << "  <head>\n";
    xml << "    <metadata>\n";
    for (const auto& [id, name] : agent_list) {
      if (name.empty()) {
        xml << "      <ttm:agent type=\"person\" xml:id=\"" << xmlEscape(id) << "\"/>\n";
      } else {
        xml << "      <ttm:agent type=\"person\" xml:id=\"" << xmlEscape(id) << "\">\n";
        xml << "        <ttm:name type=\"full\">" << xmlEscape(name) << "</ttm:name>\n";
        xml << "      </ttm:agent>\n";
      }
    }
    const std::string& ti = !result.resolved_title.empty() ? result.resolved_title : track.title;
    const std::string& ar = !result.resolved_artist.empty() ? result.resolved_artist : track.artist;
    if (!ti.empty()) {
      xml << "      <ttm:title>" << xmlEscape(ti) << "</ttm:title>\n";
    }
    if (!ar.empty()) {
      xml << "      <ttm:desc>" << xmlEscape(ar) << "</ttm:desc>\n";
    }
    xml << "    </metadata>\n";
    xml << "  </head>\n";
  }

  xml << "  <body dur=\"" << text_utils::formatTimeTtml(body_dur) << "\">\n";
  xml << "    <div begin=\"" << text_utils::formatTimeTtml(div_begin)
      << "\" end=\"" << text_utils::formatTimeTtml(div_end) << "\">\n";

  for (size_t i = 0; i < lines->size(); ++i) {
    const auto& line = (*lines)[i];
    std::string agent_id = "v1";
    if (!line.performer.empty()) {
      auto it = performer_to_agent.find(line.performer);
      if (it != performer_to_agent.end()) {
        agent_id = it->second;
      }
    }

    xml << "      <p begin=\"" << text_utils::formatTimeTtml(bounds[i].start_ms)
        << "\" end=\"" << text_utils::formatTimeTtml(bounds[i].end_ms)
        << "\" ttm:agent=\"" << xmlEscape(agent_id)
        << "\" itunes:key=\"L" << (i + 1) << "\">";

    if (include_translation && !line.translation_text.empty() && trans_mode == "replace") {
      xml << xmlEscape(line.translation_text);
    } else if (is_word_timed && !line.words.empty()) {
      int64_t cursor_ms = bounds[i].start_ms;
      for (size_t w_idx = 0; w_idx < line.words.size(); ++w_idx) {
        const auto& w = line.words[w_idx];
        int64_t ws = (w.start_ms > 0 || w_idx == 0) ? w.start_ms : cursor_ms;
        int64_t we = (w.end_ms >= ws && (w.end_ms > 0 || w.duration_ms == 0))
                         ? w.end_ms
                         : ws + std::max<int64_t>(0, w.duration_ms);
        we = std::max(ws, we);
        cursor_ms = we;

        std::string lead_ws, core, trail_ws;
        splitWordWhitespace(w.word, lead_ws, core, trail_ws);
        if (!lead_ws.empty() && w_idx > 0) {
          xml << lead_ws;
        }
        if (!core.empty()) {
          xml << "<span begin=\"" << text_utils::formatTimeTtml(ws)
              << "\" end=\"" << text_utils::formatTimeTtml(we) << "\"";
          if (w.is_background) {
            xml << " ttm:role=\"x-bg\"";
          }
          xml << ">" << xmlEscape(core) << "</span>";
        }
        if (!trail_ws.empty() && w_idx + 1 < line.words.size()) {
          xml << trail_ws;
        }
      }
    } else {
      xml << xmlEscape(line.text);
    }

    if (include_translation && !line.translation_text.empty() && trans_mode == "below" &&
        line.translation_text != line.text) {
      xml << "<span ttm:role=\"x-translation\">" << xmlEscape(line.translation_text) << "</span>";
    }

    xml << "</p>\n";
  }

  xml << "    </div>\n";
  xml << "  </body>\n";
  xml << "</tt>\n";
  return xml.str();
}

}  // namespace lyrics_pot::ttml_codec
