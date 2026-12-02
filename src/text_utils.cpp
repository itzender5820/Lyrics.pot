#include "lyrics_pot/text_utils.hpp"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <unicode/normalizer2.h>
#include <unicode/translit.h>
#include <unicode/unistr.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>

namespace lyrics_pot::text_utils {

namespace {

struct PcreCodeDeleter {
  void operator()(pcre2_code* p) const {
    if (p) pcre2_code_free(p);
  }
};

struct PcreMatchDataDeleter {
  void operator()(pcre2_match_data* p) const {
    if (p) pcre2_match_data_free(p);
  }
};

using UniquePcre = std::unique_ptr<pcre2_code, PcreCodeDeleter>;
using UniqueMatchData = std::unique_ptr<pcre2_match_data, PcreMatchDataDeleter>;

UniquePcre compileRegex(const std::string& pattern, bool case_insensitive) {
  uint32_t options = PCRE2_UTF | PCRE2_UCP;
  if (case_insensitive) {
    options |= PCRE2_CASELESS;
  }
  int errcode = 0;
  PCRE2_SIZE erroffset = 0;
  pcre2_code* raw = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.c_str()),
                                  pattern.size(),
                                  options,
                                  &errcode,
                                  &erroffset,
                                  nullptr);
  return UniquePcre(raw);
}

std::string toUtf8(const icu::UnicodeString& ustr) {
  std::string out;
  ustr.toUTF8String(out);
  return out;
}

}  // namespace

std::string trim(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) {
    ++b;
  }
  size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
    --e;
  }
  return s.substr(b, e - b);
}

std::string toLowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

std::string toUpperAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::toupper(c));
  });
  return s;
}

std::string capitalize(const std::string& s) {
  std::string out = s;
  if (!out.empty() && std::isalpha(static_cast<unsigned char>(out[0]))) {
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  }
  return out;
}

std::string replaceAll(std::string str, const std::string& from, const std::string& to) {
  if (from.empty()) return str;
  size_t start_pos = 0;
  while ((start_pos = str.find(from, start_pos)) != std::string::npos) {
    str.replace(start_pos, from.length(), to);
    start_pos += to.length();
  }
  return str;
}

std::string normalize(const std::string& s, bool empty_symbol) {
  std::string result = s;
  result = replaceAll(result, "（", "(");
  result = replaceAll(result, "）", ")");
  result = replaceAll(result, "【", "[");
  result = replaceAll(result, "】", "]");
  result = replaceAll(result, "。", ". ");
  result = replaceAll(result, "；", "; ");
  result = replaceAll(result, "：", ": ");
  result = replaceAll(result, "？", "? ");
  result = replaceAll(result, "！", "! ");
  result = replaceAll(result, "、", ", ");
  result = replaceAll(result, "，", ", ");
  result = replaceAll(result, "‘", "'");
  result = replaceAll(result, "’", "'");
  result = replaceAll(result, "′", "'");
  result = replaceAll(result, "＇", "'");
  result = replaceAll(result, "“", "\"");
  result = replaceAll(result, "”", "\"");
  result = replaceAll(result, "〜", "~");
  result = replaceAll(result, "·", "•");
  result = replaceAll(result, "・", "•");
  if (empty_symbol) {
    result = replaceAll(result, "-", " ");
    result = replaceAll(result, "/", " ");
  }
  return trim(regexReplaceAll("\\s+", result, " ", false));
}

std::string removeSongFeat(const std::string& s) {
  std::string out = regexReplaceAll("-\\s+(?:feat|with|prod).*", s, "", true);
  out = regexReplaceAll("(?:\\(|\\[)(?:feat|with|prod)\\.?\\s+.*(?:\\)|\\])$", out, "", true);
  out = trim(out);
  return out.empty() ? s : out;
}

std::string removeExtraInfo(const std::string& s) {
  return regexReplaceAll("\\s-\\s.*", s, "", false);
}

std::string unicodeNfkcLowerAlnum(const std::string& s) {
  UErrorCode status = U_ZERO_ERROR;
  const icu::Normalizer2* nfkc = icu::Normalizer2::getNFKCInstance(status);
  icu::UnicodeString ustr = icu::UnicodeString::fromUTF8(s);
  if (U_SUCCESS(status) && nfkc) {
    icu::UnicodeString normalized = nfkc->normalize(ustr, status);
    if (U_SUCCESS(status)) {
      ustr = normalized;
    }
  }
  ustr.toLower();
  std::string utf8 = toUtf8(ustr);
  utf8 = regexReplaceAll("[^\\p{L}\\p{N}]+", utf8, " ", false);
  return trim(utf8);
}

std::string normalizeTitleForMatch(const std::string& s) {
  std::string stripped = regexReplaceAll(
      "\\s*[\\[\\(](?:feat(?:uring)?|ft|with)\\.?\\s+[^\\)\\]]*[\\)\\]]", s, "", true);
  stripped = regexReplaceAll("\\s+(?:[-–—]\\s*)?(?:feat(?:uring)?|ft)\\.?\\s+.+$", stripped, "", true);
  return unicodeNfkcLowerAlnum(stripped);
}

bool containsHanCharacter(const std::string& s) {
  return regexTest("\\p{Script=Han}", s, false);
}

std::string toSimplifiedChinese(const std::string& s) {
  static std::mutex mu;
  static std::unique_ptr<icu::Transliterator> trans;
  static bool initialized = false;

  std::lock_guard<std::mutex> lock(mu);
  if (!initialized) {
    initialized = true;
    UErrorCode status = U_ZERO_ERROR;
    trans.reset(icu::Transliterator::createInstance("Traditional-Simplified", UTRANS_FORWARD, status));
    if (U_FAILURE(status)) {
      trans.reset();
    }
  }
  if (!trans) {
    return s;
  }
  icu::UnicodeString ustr = icu::UnicodeString::fromUTF8(s);
  trans->transliterate(ustr);
  return toUtf8(ustr);
}

bool isValidIsrc(const std::string& s) {
  return regexTest("^[A-Z]{2}[A-Z0-9]{3}\\d{7}$", s, true);
}

std::string extractSpotifyTrackId(const std::string& uri_or_id) {
  std::string t = trim(uri_or_id);
  if (t.empty()) return "";
  const std::string prefix = "spotify:track:";
  if (t.rfind(prefix, 0) == 0) {
    return t.substr(prefix.size());
  }
  // Also handle open.spotify.com/track/<id>
  size_t pos = t.find("/track/");
  if (pos != std::string::npos) {
    std::string rest = t.substr(pos + 7);
    size_t q = rest.find_first_of("?/#");
    return q == std::string::npos ? rest : rest.substr(0, q);
  }
  return t;
}

bool regexTest(const std::string& pattern, const std::string& text, bool case_insensitive) {
  UniquePcre re = compileRegex(pattern, case_insensitive);
  if (!re) return false;
  UniqueMatchData md(pcre2_match_data_create_from_pattern(re.get(), nullptr));
  if (!md) return false;
  int rc = pcre2_match(re.get(),
                       reinterpret_cast<PCRE2_SPTR>(text.c_str()),
                       text.size(),
                       0,
                       0,
                       md.get(),
                       nullptr);
  return rc >= 0;
}

std::string regexReplaceAll(const std::string& pattern,
                            const std::string& text,
                            const std::string& replacement,
                            bool case_insensitive) {
  UniquePcre re = compileRegex(pattern, case_insensitive);
  if (!re) return text;
  uint32_t sub_opts = PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_EXTENDED;
  size_t out_len = text.size() * 2 + 64;
  std::string out(out_len, '\0');
  int rc = pcre2_substitute(re.get(),
                            reinterpret_cast<PCRE2_SPTR>(text.c_str()),
                            text.size(),
                            0,
                            sub_opts,
                            nullptr,
                            nullptr,
                            reinterpret_cast<PCRE2_SPTR>(replacement.c_str()),
                            replacement.size(),
                            reinterpret_cast<PCRE2_UCHAR*>(out.data()),
                            &out_len);
  if (rc == PCRE2_ERROR_NOMEMORY) {
    out.resize(out_len + 16);
    rc = pcre2_substitute(re.get(),
                          reinterpret_cast<PCRE2_SPTR>(text.c_str()),
                          text.size(),
                          0,
                          sub_opts,
                          nullptr,
                          nullptr,
                          reinterpret_cast<PCRE2_SPTR>(replacement.c_str()),
                          replacement.size(),
                          reinterpret_cast<PCRE2_UCHAR*>(out.data()),
                          &out_len);
  }
  if (rc < 0) {
    return text;
  }
  out.resize(out_len);
  return out;
}

std::string formatTimeLrc(int64_t ms, int subsec_digits) {
  if (ms < 0) ms = 0;
  char buf[32];
  if (subsec_digits == 3) {
    int64_t total_ms = ms;
    int64_t minutes = total_ms / 60000;
    int64_t rem = total_ms % 60000;
    int64_t seconds = rem / 1000;
    int64_t millis = rem % 1000;
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%03lld",
                  static_cast<long long>(minutes),
                  static_cast<long long>(seconds),
                  static_cast<long long>(millis));
  } else {
    int64_t total_cs = static_cast<int64_t>(std::llround(static_cast<double>(ms) / 10.0));
    int64_t minutes = total_cs / 6000;
    int64_t rem = total_cs % 6000;
    int64_t seconds = rem / 100;
    int64_t cs = rem % 100;
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%02lld",
                  static_cast<long long>(minutes),
                  static_cast<long long>(seconds),
                  static_cast<long long>(cs));
  }
  return buf;
}

std::string formatTimeTtml(int64_t ms) {
  if (ms < 0) ms = 0;
  int64_t hours = ms / 3600000;
  int64_t rem = ms % 3600000;
  int64_t minutes = rem / 60000;
  rem %= 60000;
  int64_t seconds = rem / 1000;
  int64_t millis = rem % 1000;
  char buf[40];
  if (hours > 0) {
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld.%03lld",
                  static_cast<long long>(hours),
                  static_cast<long long>(minutes),
                  static_cast<long long>(seconds),
                  static_cast<long long>(millis));
  } else {
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%03lld",
                  static_cast<long long>(minutes),
                  static_cast<long long>(seconds),
                  static_cast<long long>(millis));
  }
  return buf;
}

std::optional<int64_t> parseLrcTimestampMs(const std::string& ts) {
  std::string s = trim(ts);
  if (s.empty()) return std::nullopt;
  // Strip wrapping brackets if present
  if ((s.front() == '[' && s.back() == ']') || (s.front() == '<' && s.back() == '>')) {
    s = s.substr(1, s.size() - 2);
  }
  size_t colon = s.find(':');
  if (colon == std::string::npos) return std::nullopt;
  try {
    int64_t minutes = std::stoll(s.substr(0, colon));
    std::string sec_part = s.substr(colon + 1);
    // Support mm:ss:cs as well as mm:ss.xx
    std::replace(sec_part.begin(), sec_part.end(), ':', '.');
    double seconds = std::stod(sec_part);
    if (minutes < 0 || seconds < 0.0) return std::nullopt;
    return static_cast<int64_t>(std::llround(static_cast<double>(minutes) * 60000.0 + seconds * 1000.0));
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<int64_t> parseTtmlTimestampMs(const std::string& ts) {
  std::string s = trim(ts);
  if (s.empty()) return std::nullopt;

  // Check suffix units: ms, s, m, h
  if (s.size() >= 2 && s.substr(s.size() - 2) == "ms") {
    try {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 2))));
    } catch (...) {
      return std::nullopt;
    }
  }
  if (!s.empty() && s.back() == 's') {
    try {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 1)) * 1000.0));
    } catch (...) {
      return std::nullopt;
    }
  }
  if (!s.empty() && s.back() == 'm') {
    try {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 1)) * 60000.0));
    } catch (...) {
      return std::nullopt;
    }
  }
  if (!s.empty() && s.back() == 'h') {
    try {
      return static_cast<int64_t>(std::llround(std::stod(s.substr(0, s.size() - 1)) * 3600000.0));
    } catch (...) {
      return std::nullopt;
    }
  }

  // Colon-separated: HH:MM:SS(.mmm), MM:SS(.mmm), or plain seconds SS(.mmm)
  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    size_t pos = s.find(':', start);
    if (pos == std::string::npos) {
      parts.push_back(s.substr(start));
      break;
    }
    parts.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }

  try {
    if (parts.size() == 1) {
      return static_cast<int64_t>(std::llround(std::stod(parts[0]) * 1000.0));
    }
    if (parts.size() == 2) {
      int64_t m = std::stoll(parts[0]);
      double sec = std::stod(parts[1]);
      return static_cast<int64_t>(std::llround(static_cast<double>(m) * 60000.0 + sec * 1000.0));
    }
    if (parts.size() >= 3) {
      int64_t h = std::stoll(parts[0]);
      int64_t m = std::stoll(parts[1]);
      double sec = std::stod(parts[2]);
      return static_cast<int64_t>(std::llround(static_cast<double>(h) * 3600000.0 +
                                               static_cast<double>(m) * 60000.0 + sec * 1000.0));
    }
  } catch (...) {
    return std::nullopt;
  }
  return std::nullopt;
}

std::string sanitizeFilename(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
      out.push_back('_');
    } else if (c < 32) {
      out.push_back('_');
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return trim(out);
}

}  // namespace lyrics_pot::text_utils
