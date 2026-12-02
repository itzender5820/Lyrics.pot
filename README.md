# lyrics-pot

A C++20 CLI port of Spicetify's `lyrics-plus` custom app, with all frequently changing endpoints, headers, provider priorities, matching tolerances, and format defaults externalized to a `.env` file that the compiled binary pulls dynamically on the fly.

---

## Features

- **Full `lyrics-plus` Provider & Orchestration Parity**:
  - **`lrclib`**: Queries `/api/get` with `/api/search` fallback; parses `Lyricsfile` v1.0 YAML word timing, synced/enhanced LRC, plain lyrics, and instrumental flags.
  - **`lrcred`**: Direct ISRC lookup (`/s/<ISRC>.json`) or normalized title/artist/duration search (`/search.json`) and `.lyricsfile.yaml` word-by-word parsing.
  - **`netease`**: Search & lyric fetch supporting `klyric` word-by-word karaoke, `lrc` line-synced/unsynced with configurable credit-line regex filtering, and `tlyric` translations.
  - **`spotify`**: Official `color-lyrics/v2/track` API (`LINE_SYNCED`, `SYLLABLE_SYNCED`, unsynced) using `SPOTIFY_BEARER_TOKEN` or `SPOTIFY_SP_DC` token exchange from `.env`.
  - **`genius`**: Title-variant search (`removeExtraInfo`, `removeSongFeat`) + HTML scraping via `libxml2` (`div[data-lyrics-container="true"]`).
  - **`local`**: Local cache / override directory supporting `.json`, `.ttml`, `.lyricsfile.yaml`, `.yaml`, `.yml`, `.lrc`, and `.txt`.
  - **`ttml` (optional)**: Configurable template-based custom TTML endpoint driven completely from `.env`.
- **On-the-Fly `.env` Configuration & Hot Reload**:
  - Reads `.env` dynamically on every execution without recompiling.
  - In `--watch` / `--interactive` mode, checks `.env` `mtime` and file size before every query and hot-reloads modified values live.
- **Target Modes & Formats**:
  - `--enhanced`: Strictly targets word-by-word synced (`karaoke`) lyrics across word-capable providers (continuing past line-only providers until word timings are found).
  - `--format="<FORMAT>"`: Supports `TTML`, `LRC`, `ELRC`, `TXT`, `JSON`, `YAML`, and `any`.
    - `TTML` emits W3C / Apple-style TTML XML (`itunes:timing="Word"` with `<span begin="..." end="...">` when word timings exist, or `itunes:timing="Line"` for line-synced).
    - `LRC` emits standard `[mm:ss.xx]line` LRC (or Enhanced LRC when paired with `--enhanced`).
    - `ELRC` emits Enhanced LRC (`<mm:ss.xx>word` prefix or `word<mm:ss.xx>` suffix, configurable via `.env`).
    - `any` automatically outputs the richest available tier (`karaoke` → Enhanced LRC, `synced` → LRC, `unsynced`/`genius` → plain text).

---

## Dependencies & Build

Required libraries (Termux / Debian / Ubuntu / Linux):
- C++20 compiler (`clang++` or `g++`) and `cmake` (>= 3.16), `pkg-config`
- `libcurl`
- `nlohmann_json`
- `yaml-cpp`
- `pugixml`
- `libxml-2.0`
- `libpcre2-8`
- `icu-uc`, `icu-i18n`

Build and run unit tests:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

This produces:
- `./build/lyrics-pot` — CLI binary
- `./build/lyrics_pot_tests` — unit test binary

---

## CLI Reference

```text
lyrics-pot [OPTIONS]
```

### Track Metadata Options
| Flag | Description |
| --- | --- |
| `-t`, `--title <TITLE>` | Song title (required unless `--uri`, `--isrc`, `--watch`, or `--show-config`) |
| `-a`, `--artist <ARTIST>` | Artist name |
| `-A`, `--album <ALBUM>` | Album name (improves Netease / LRCLIB / lrc.red matching) |
| `-d`, `--duration <DUR>` | Track duration in seconds (e.g. `200.04`, `200s`) or milliseconds (`200040ms`) |
| `--isrc <ISRC>` | Track ISRC (enables direct `lrc.red` `/s/<ISRC>.json` lookup) |
| `--uri <URI>` | Spotify track URI or ID (`spotify:track:...` or `https://open.spotify.com/track/...`) |

### Targeting & Format Options
| Flag | Description |
| --- | --- |
| `-e`, `--enhanced[=bool]` | Target word-by-word synced (`karaoke`) lyrics across word-capable providers |
| `-f`, `--format=<FORMAT>` | Target format: `TTML`, `LRC`, `ELRC`, `TXT` (`plain`/`unsynced`), `JSON`, `YAML` (`lyricsfile`), or `any` |
| `--fallback[=bool]` | Allow falling back to line-synced/unsynced if requested target (`--enhanced` or timed format) is unavailable |

### Runtime & Output Options
| Flag | Description |
| --- | --- |
| `-p`, `--provider <LIST>` | Override provider order for this run (comma-separated: `local,ttml,lrclib,lrcred,netease,spotify,genius`) |
| `--delay <MS>` | Shift all timestamps by `<MS>` milliseconds (overrides `GLOBAL_DELAY_MS`) |
| `--translate[=bool]` | Include translation lines when available (e.g. Netease `tlyric`) |
| `--env <PATH>` | Explicit path to `.env` file |
| `--no-cache`, `--refresh` | Skip reading from `local` cache |
| `--save-cache` | Save resolved lyrics JSON to `LOCAL_CACHE_DIR` |
| `-o`, `--output <FILE>` | Write lyrics output to `<FILE>` instead of stdout |
| `--watch`, `--interactive` | Read track queries from stdin (`Title \| Artist [\| Album \| Duration]`), auto-reloading `.env` when modified |
| `--show-config` | Print active `.env` path and resolved provider configuration |
| `-v`, `--verbose` | Log provider trace and decisions to stderr |
| `-h`, `--help` | Print CLI help |

### Exit Codes
| Code | Meaning |
| --- | --- |
| `0` | Success |
| `1` | Invalid CLI arguments or missing required track identifier |
| `2` | No lyrics found matching the requested target (e.g. `--enhanced` or timed format unavailable) |
| `3` | Failed writing `--output` file |

---

## `.env` Configuration Reference

### `.env` Discovery Order
1. `--env <PATH>` CLI argument
2. `LYRICS_POT_ENV` environment variable
3. `./.env` in the current working directory
4. `<executable_dir>/.env` (or its parent directory, e.g. repo root when running `./build/lyrics-pot`)
5. `~/.config/lyrics-pot/.env`

Values in `.env` support `#` comments, single/double quotes, `\n`/`\t` escapes inside double quotes, `export KEY=VAL`, and `${VAR}` expansion. Copy [`.env.example`](file:///data/data/com.termux/files/home/workspace/lyrics-pot/.env.example) to `.env` to customize.

### General & Formatting Variables
| Variable | Default | Description |
| --- | --- | --- |
| `PROVIDERS_ORDER` | `local,ttml,lrclib,lrcred,netease,spotify,genius` | Provider priority order |
| `DEFAULT_FORMAT` | `any` | Default `--format` when not passed via CLI |
| `DEFAULT_ENHANCED` | `false` | Default `--enhanced` state when not passed via CLI |
| `ALLOW_FALLBACK` | `false` | Default `--fallback` behavior |
| `PREFER_ENHANCED_FOR_TTML` | `false` | When `true` and requesting `TTML` without `--enhanced`, scan remaining providers for word timing before accepting line-only |
| `GLOBAL_DELAY_MS` | `0` | Global timestamp offset in milliseconds |
| `PAUSE_LINE_THRESHOLD_MS` | `8000` | Long pause threshold metadata |
| `DEBUG_LOGGING` | `false` | Enable verbose logging by default |
| `HTTP_TIMEOUT_MS` | `10000` | Total HTTP request timeout (ms) |
| `HTTP_CONNECT_TIMEOUT_MS` | `5000` | HTTP connect timeout (ms) |
| `HTTP_FOLLOW_REDIRECTS` | `true` | Follow HTTP 3xx redirects |
| `HTTP_PROXY` | *(empty)* | Optional proxy URL for `libcurl` |
| `HTTP_USER_AGENT` | `lyrics-pot/1.0` | Fallback `User-Agent` header |
| `LRC_MS_DIGITS` | `2` | Sub-second precision in LRC (`2` = `[mm:ss.xx]`, `3` = `[mm:ss.xxx]`) |
| `LRC_INCLUDE_METADATA_TAGS` | `true` | Emit `[ti:]`, `[ar:]`, `[al:]`, `[length:]` header tags |
| `ELRC_TAG_STYLE` | `prefix` | Word timestamp style: `prefix` (`<mm:ss.xx>word`) or `suffix` (`word<mm:ss.xx>`) |
| `TTML_INCLUDE_METADATA` | `true` | Emit `<head><metadata>` (`<ttm:agent>`, `<ttm:title>`, `<ttm:desc>`) |
| `TTML_DEFAULT_LANG` | `en` | Fallback `xml:lang` attribute on `<tt>` |
| `TTML_DEFAULT_LINE_DURATION_MS` | `5000` | Fallback duration for last line when no track duration or end time is present |
| `USE_NATIVE_RAW_OUTPUT` | `false` | Pass through raw TTML/LRC/YAML payload unchanged when `delay == 0` |
| `TRANSLATION_ENABLED` | `false` | Enable translation output by default |
| `TRANSLATION_SOURCE` | `none` | Translation source (`none` or `neteaseTranslation`) |
| `TRANSLATION_DISPLAY_MODE` | `replace` | `replace` original line or emit `below` original line |

### Provider Variables
| Provider | Variables |
| --- | --- |
| **`local`** | `PROVIDER_LOCAL_ENABLED`, `AUTO_CACHE`, `LOCAL_CACHE_DIR` |
| **`lrclib`** | `PROVIDER_LRCLIB_ENABLED`, `LRCLIB_BASE_URL`, `LRCLIB_GET_PATH`, `LRCLIB_SEARCH_PATH`, `LRCLIB_SEARCH_FALLBACK`, `LRCLIB_USER_AGENT`, `LRCLIB_DURATION_TOLERANCE_SEC` |
| **`lrcred`** | `PROVIDER_LRCRED_ENABLED`, `LRCRED_BASE_URL`, `LRCRED_SEARCH_PATH`, `LRCRED_TRACK_PATH_PREFIX`, `LRCRED_CLIENT_ID`, `LRCRED_DURATION_TOLERANCE_SEC` |
| **`netease`** | `PROVIDER_NETEASE_ENABLED`, `NETEASE_BASE_URL`, `NETEASE_SEARCH_PATH`, `NETEASE_LYRIC_PATH`, `NETEASE_REFERER`, `NETEASE_USER_AGENT`, `NETEASE_DURATION_TOLERANCE_MS`, `NETEASE_INSTRUMENTAL_TEXT`, `NETEASE_CREDIT_REGEX` |
| **`spotify`** | `PROVIDER_SPOTIFY_ENABLED`, `SPOTIFY_BASE_URL`, `SPOTIFY_LYRICS_PATH`, `SPOTIFY_QUERY_PARAMS`, `SPOTIFY_TOKEN_URL`, `SPOTIFY_SEARCH_URL`, `SPOTIFY_SEARCH_ENABLED`, `SPOTIFY_BEARER_TOKEN`, `SPOTIFY_SP_DC`, `SPOTIFY_USER_AGENT` |
| **`genius`** | `PROVIDER_GENIUS_ENABLED`, `GENIUS_API_BASE_URL`, `GENIUS_SEARCH_PATH`, `GENIUS_PER_PAGE`, `GENIUS_VERSION_INDEX`, `GENIUS_ACCESS_TOKEN`, `GENIUS_USER_AGENT`, `GENIUS_LYRICS_SELECTOR_ATTR`, `GENIUS_LYRICS_SELECTOR_VAL` |
| **`ttml`** | `PROVIDER_TTML_ENABLED`, `TTML_SEARCH_URL`, `TTML_LYRICS_URL`, `TTML_HEADERS` (`Key: Value; ...`), `TTML_JSON_FIELD` (URL templates support `{title}`, `{artist}`, `{album}`, `{duration}`, `{duration_ms}`, `{isrc}`, `{query}`, `{id}`) |

---

## Examples

```bash
# Auto mode ("any" format)
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd"

# Target word-by-word synced lyrics in TTML XML format
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd" --enhanced --format="TTML"

# Target standard LRC or Enhanced LRC
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd" --format="LRC"
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd" --format="LRC" --enhanced

# Target any format while strictly requiring word-by-word sync
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd" --enhanced --format="any"

# Target a specific provider with translations enabled
./build/lyrics-pot --title "Blinding Lights" --artist "The Weeknd" --provider netease --format="LRC" --translate

# Query Spotify using token from .env and track URI
./build/lyrics-pot --uri "spotify:track:0VjIjW4GlUZAMYd2vXMi3b" --provider spotify --format="LRC"

# Inspect active .env configuration pulled on the fly
./build/lyrics-pot --show-config

# Watch mode: hot-reloads .env whenever edited on disk
printf "Blinding Lights | The Weeknd\n" | ./build/lyrics-pot --watch --format="TTML" --enhanced -v
```

---

## Project Layout

```text
lyrics-pot/
├── CMakeLists.txt
├── .env
├── .env.example
├── README.md
├── include/lyrics_pot/
│   ├── app.hpp
│   ├── env_config.hpp
│   ├── http_client.hpp
│   ├── json_codec.hpp
│   ├── lrc_codec.hpp
│   ├── lyricsfile_codec.hpp
│   ├── provider.hpp
│   ├── text_utils.hpp
│   ├── ttml_codec.hpp
│   ├── types.hpp
│   └── providers/
│       ├── genius_provider.hpp
│       ├── local_provider.hpp
│       ├── lrclib_provider.hpp
│       ├── lrcred_provider.hpp
│       ├── netease_provider.hpp
│       ├── spotify_provider.hpp
│       └── ttml_provider.hpp
├── src/
│   ├── main.cpp
│   ├── app.cpp
│   ├── env_config.cpp
│   ├── http_client.cpp
│   ├── json_codec.cpp
│   ├── lrc_codec.cpp
│   ├── lyricsfile_codec.cpp
│   ├── provider_engine.cpp
│   ├── text_utils.cpp
│   ├── ttml_codec.cpp
│   └── providers/
│       ├── genius_provider.cpp
│       ├── local_provider.cpp
│       ├── lrclib_provider.cpp
│       ├── lrcred_provider.cpp
│       ├── netease_provider.cpp
│       ├── spotify_provider.cpp
│       └── ttml_provider.cpp
└── tests/
    └── test_codecs.cpp
```
