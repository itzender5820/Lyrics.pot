cmake_minimum_required(VERSION 3.16)
project(lyrics-pot VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(NLOHMANN_JSON REQUIRED IMPORTED_TARGET nlohmann_json)
pkg_check_modules(YAML_CPP REQUIRED IMPORTED_TARGET yaml-cpp)
pkg_check_modules(PUGIXML REQUIRED IMPORTED_TARGET pugixml)
pkg_check_modules(LIBXML2 REQUIRED IMPORTED_TARGET libxml-2.0)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)
pkg_check_modules(ICU_UC REQUIRED IMPORTED_TARGET icu-uc)
pkg_check_modules(ICU_I18N REQUIRED IMPORTED_TARGET icu-i18n)

add_library(lyrics_pot_core STATIC
  src/env_config.cpp
  src/http_client.cpp
  src/text_utils.cpp
  src/lrc_codec.cpp
  src/ttml_codec.cpp
  src/lyricsfile_codec.cpp
  src/json_codec.cpp
  src/provider_engine.cpp
  src/providers/lrclib_provider.cpp
  src/providers/lrcred_provider.cpp
  src/providers/netease_provider.cpp
  src/providers/spotify_provider.cpp
  src/providers/genius_provider.cpp
  src/providers/ttml_provider.cpp
  src/providers/local_provider.cpp
  src/app.cpp
)

target_include_directories(lyrics_pot_core
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(lyrics_pot_core
  PUBLIC
    PkgConfig::CURL
    PkgConfig::NLOHMANN_JSON
    PkgConfig::YAML_CPP
    PkgConfig::PUGIXML
    PkgConfig::LIBXML2
    PkgConfig::PCRE2
    PkgConfig::ICU_UC
    PkgConfig::ICU_I18N
)

target_compile_options(lyrics_pot_core PRIVATE -Wall -Wextra -Wpedantic -DPCRE2_CODE_UNIT_WIDTH=8)

add_executable(lyrics-pot src/main.cpp)
target_link_libraries(lyrics-pot PRIVATE lyrics_pot_core)
target_compile_options(lyrics-pot PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(lyrics_pot_tests tests/test_codecs.cpp)
target_link_libraries(lyrics_pot_tests PRIVATE lyrics_pot_core)
target_compile_options(lyrics_pot_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME lyrics_pot_unit_tests COMMAND lyrics_pot_tests)
