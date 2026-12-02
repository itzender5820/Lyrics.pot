#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lyrics_pot {

namespace text_utils {

std::string trim(const std::string& s);
std::string toLowerAscii(std::string s);
std::string toUpperAscii(std::string s);
std::string capitalize(const std::string& s);

// Ports of lyrics-plus Utils.normalize / removeSongFeat / removeExtraInfo
std::string normalize(const std::string& s, bool empty_symbol = true);
std::string removeSongFeat(const std::string& s);
std::string removeExtraInfo(const std::string& s);

// Ports of ProviderLRCRed.normalize / normalizeTitle (Unicode NFKC, lowercase, keep \p{L}\p{N})
std::string unicodeNfkcLowerAlnum(const std::string& s);
std::string normalizeTitleForMatch(const std::string& s);

// Han & CJK helpers (replaces Utils.containsHanCharacter & OpenCC)
bool containsHanCharacter(const std::string& s);
std::string toSimplifiedChinese(const std::string& s);

// ISRC & Spotify ID helpers
bool isValidIsrc(const std::string& s);
std::string extractSpotifyTrackId(const std::string& uri_or_id);

// Regex utilities powered by PCRE2 (UTF-8 + UCP)
bool regexTest(const std::string& pattern, const std::string& text, bool case_insensitive = true);
std::string regexReplaceAll(const std::string& pattern,
                            const std::string& text,
                            const std::string& replacement,
                            bool case_insensitive = true);

// Timestamp formatting & parsing
std::string formatTimeLrc(int64_t ms, int subsec_digits = 2);
std::string formatTimeTtml(int64_t ms);
std::optional<int64_t> parseLrcTimestampMs(const std::string& ts);
std::optional<int64_t> parseTtmlTimestampMs(const std::string& ts);

// Sanitize strings for safe cache filenames
std::string sanitizeFilename(const std::string& s);
std::string replaceAll(std::string str, const std::string& from, const std::string& to);

}  // namespace text_utils

}  // namespace lyrics_pot
