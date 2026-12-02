#pragma once

#include "lyrics_pot/env_config.hpp"
#include "lyrics_pot/types.hpp"

#include <string>
#include <vector>

namespace lyrics_pot {

struct CliParseResult {
  bool show_help = false;
  bool ok = true;
  std::string error_message;
  QueryOptions options;
};

class LyricsApp {
 public:
  static CliParseResult parseArgs(int argc, char* argv[]);
  static std::string usageText(const char* prog_name);

  static std::string formatOutput(const LyricsResult& result,
                                  const QueryOptions& options,
                                  const EnvConfig& cfg);

  static int run(int argc, char* argv[]);
};

}  // namespace lyrics_pot
