# QUALITY.md

## Verification checklist

Status key: **PASS** — executed and passed; **FAIL** — executed and failed;
**PARTIAL** — only part of the check was executed or verified; **NOT TESTED** —
not executed; **NOT APPLICABLE** — genuinely irrelevant.

Revision audited: `0.2.3-dev` (commit tagged `0.2.3-dev` on top of `f80fe25`),
including the latest source, test, and documentation changes.
Commands below were run from `/home/deferred/Projects/bare` unless an absolute
build directory is shown.

### PASS 1 — Audit and implementation

| Check | Status | Evidence |
| --- | --- | --- |
| Inspect the repository and the working-tree changes | PASS | Read all modified modules (`config`, `http`, `download`, `main`, `tui*`, `tui_layout`, `tui_render`, `tui_settings`, `tui_show`), `CMakeLists.txt`, `tests/regression.cpp`, `README.md`, and `ARCHITECTURE.md`. |
| Identify the requested settings expansion and wiring points | PASS | Added eleven settings (`user_agent`, `connect_timeout`, `transfer_timeout`, `max_response_mb`, `max_redirects`, `allow_private_addresses`, `theme`, `underline_links`, `status_hints`, `tab_width`, `page_width`) alongside the existing five settings; wired persistence, networking, downloads, layout, rendering, and theme lifecycle. |
| Extend config model, defaults, parsing, and saving | PASS | `Config` now defaults and persists all sixteen settings under `$XDG_CONFIG_HOME/bare/config`; bounded integers and booleans reject invalid values back to defaults; `valid_theme()` accepts only `default`, `mono`, `green`, `amber`, `ocean`; `history_limit` parsing is bounded 1–1000000. Regression tests assert defaults, rejected invalid values, accepted values, `save()` output, reload, and theme validation. |
| Wire network settings into page fetches and downloads | PASS | `main.cpp` applies `http_version`, `user_agent`, `max_redirects`, `allow_private_addresses`, timeouts, and `max_response_mb` through `apply_client_config()` in both pipeline and interactive modes; downloads receive `DownloadOptions` built from the same config. `HttpClient::setUserAgent` strips CR/LF and falls back to the default; `setMaxRedirects(0)` disables redirect following. Ad-hoc e2e script verified default private-address blocking, opt-in loopback access, custom `User-Agent` on the wire, `max_redirects=0` returning `HTTP 302`, `max_redirects=1` following one hop, and configured transfer timeout. |
| Implement themes and visual controls | PASS | `Tui::applyTheme()` configures ncurses color pairs for all five themes, disables color pairs for `mono`, and selects with reverse video when colors are unavailable; page rendering supports `underline_links`, `status_hints`, and centered `page_width`; layout uses configurable `tab_width`. PTY checks verified all five palettes' escape sequences, mono reverse selection with no color escapes, underline on/off, status hints on/off, and content centered at column 31 for `page_width=20` in an 80-column terminal. |
| Replace the fixed settings form with a scrollable editor | PASS | `tui_settings.cpp` now edits all sixteen fields with generic text, integer, choice, and toggle control kinds, validates ranges before saving, saves atomically, and supports Save/Cancel. PTY tests edited visual and network fields through the UI, scrolled to the last field on a 12-row terminal, rejected an out-of-range page width with `Page width must be 0..1000` while leaving the file unchanged, and confirmed Esc cancel leaves config unchanged. |
| Apply visual changes immediately after saving settings | PASS | `Tui::show` reapplies the theme and rebuilds the layout after a successful settings save. A PTY test changed `theme` from `default` to `green` in the settings UI and observed the green palette applied on the re-rendered page and `theme=green` persisted. |
| Update documentation | PASS | `README.md` documents the new features, settings ranges/defaults, security defaults, and test coverage; `ARCHITECTURE.md` describes the expanded config model, theme application, layout/render options, and config-driven download options. This file records exact verification evidence and limitations. |

### PASS 2 — Independent self-review

| Check | Status | Evidence |
| --- | --- | --- |
| Review every modified source/header/document diff | PASS | Re-read the complete diffs for config, HTTP, downloads, main wiring, theme/layout/render/settings TUI code, tests, and documentation. |
| Look for memory and lifetime bugs | PARTIAL | Reviewed std::string/std::vector field ownership in `configScreen`, ncurses attribute pairing, curl option lifetimes, and header-list cleanup. ASAN/UBSAN/LSAN regression passes; interactive ncurses PTY checks ran against the normal binary, not under sanitizers. |
| Look for incorrect assumptions | PASS | Checked libcurl `CURLOPT_MAXREDIRS`/`CURLOPT_FOLLOWLOCATION` behavior for zero and positive limits (including `CURLE_TOO_MANY_REDIRS`), `CURLOPT_USERAGENT` propagation, ncurses `has_colors()` vs theme `mono` behavior, UTF-8 cursor movement in settings, and display-width wrapping for configured tabs/page width. |
| Look for regressions | PASS | Normal warning build, default build, normal regression, ASAN/UBSAN/LSAN, TSan, clang-tidy, and targeted PTY/e2e checks all completed as recorded below; existing regression tests remain enabled and pass. |
| Look for missing error handling | PASS | Config parsing ignores malformed values safely; UI validates ranges and non-empty User-Agent before saving; `Config::save()` failure is reported without committing the candidate config; UA sanitization prevents header injection; download temp files are removed on failure; HTTP redirect/status/timeout/size errors remain reported. |
| Look for incorrect ownership | PASS | `HttpClient` retains ownership of its curl handle; `DownloadOptions` is passed by const reference; theme strings are validated before use; `configScreen` stores pointers only to stack/local values that outlive the editor loop; ncurses color pairs are reinitialized in place. |
| Look for resource leaks | PARTIAL | ASAN/LSAN regression passed with `detect_leaks=1`; interactive PTY paths were not exhaustively run under leak detection. |
| Look for security bypasses | PASS | Default `allow_private_addresses=false` preserves the SSRF socket guard for pages, redirects, and downloads; enabling it is explicit and documented. HTTP(S)-only protocol allowlists, non-2xx rejection, response cap, control-character stripping, and filename sanitization remain intact. Reviewed config injection paths: UI text fields filter control characters and UA strips CR/LF. |
| Look for incomplete edge cases | PARTIAL | Remaining limitations are listed under “Remaining planned improvements and known problems”. |
| Look for unnecessary complexity | PASS | Changes stayed within existing modules: one generic settings field table, one theme application method, and small option structs; no speculative rewrite was introduced. |
| Look for tests that pass without testing intended behavior | PASS | Committed tests assert observable config bytes/defaults, layout strings, server-observed `User-Agent`, redirect outcomes, file absence after failed downloads, and timeout errors. PTY checks assert config persistence, validation notices, screen text, centering columns, and specific ncurses color/attribute escape sequences. |

### PASS 3 — Build and execution

| Check | Status | Evidence |
| --- | --- | --- |
| Normal warning build | PASS | `cmake -S . -B /tmp/opencode/bare-warn -DBARE_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Werror' && cmake --build /tmp/opencode/bare-warn -j 2` completed with no compiler warnings and built both targets. |
| Default build | PASS | `cmake -S . -B /tmp/opencode/bare-normal -DBARE_BUILD_TESTS=ON && cmake --build /tmp/opencode/bare-normal -j 2` completed and built both targets. |
| Regression tests | PASS | `ctest --test-dir /tmp/opencode/bare-normal --output-on-failure` → `1/1 Test #1: bare_regression ... Passed` (2.20 s). Tests cover config defaults/invalid fallback/round-trip/theme values, tab-width layout and wrapping, custom UA for HTTP and downloads, redirect limits 0/1/2 with the new two-hop redirect fixture, download cleanup, plus the prior HTTP/SSRF/timeout/parser/form/URL/persistence coverage. The warning build test run also passed (2.20 s). |
| Sanitizer build and tests (ASAN/UBSAN/LSAN) | PASS | `/tmp/opencode/bare-asan` built after the final source changes; `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest --test-dir /tmp/opencode/bare-asan --output-on-failure` → `1/1` passed (2.34 s), no sanitizer diagnostics. |
| Thread sanitizer build and tests | PASS | `/tmp/opencode/bare-tsan` built after the final source changes; `TSAN_OPTIONS='halt_on_error=1 second_deadlock_stack=1' ctest --test-dir /tmp/opencode/bare-tsan --output-on-failure` → `1/1` passed (2.30 s), no diagnostics from the threaded loopback test server. |
| Static analysis | PARTIAL | `clang-tidy` 23.1.7 over all `src/*.cpp` with `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` and `--extra-arg=-std=c++20`: 0 errors, 146 warnings. Breakdown: 64 `portability-avoid-pragma-once`, 41 `bugprone-signed-bitwise`, 17 `performance-enum-size`, 17 `bugprone-easily-swappable-parameters`, 2 `bugprone-branch-clone`, and one each of `performance-use-std-move`, `performance-unnecessary-copy-initialization`, `performance-inefficient-vector-operation`, `bugprone-signed-char-misuse`, and `bugprone-empty-catch`. No analyzer errors; remaining findings are style/refactor suggestions. |
| Targeted PTY settings checks (ad-hoc, not committed) | PASS | `/tmp/opencode/pty_new_settings.py` verified visual-field editing (`theme=amber`, underlines off, status hints off, `tab_width=8`, `page_width=100`), network-field editing (`user_agent=PTYAgent/42`, `http_version=1.1`, timeouts 7/45, max redirects 3, max response 16, private addresses on), out-of-range validation failure leaving config unchanged, scrolling to the last field on a 12-row terminal, and status hints hidden with mono theme. `/tmp/opencode/pty_settings_cancel.py` verified Esc cancel does not persist edits. |
| Targeted PTY rendering checks (ad-hoc, not committed) | PASS | `/tmp/opencode/pty_theme_palettes.py` verified all five themes: expected ncurses color sequences for `default`, `green`, `amber`, `ocean`, and reverse selection with no color sequences for `mono`. `/tmp/opencode/pty_render_checks.py` verified `page_width=20` centers content at column 31 in 80 columns and mono/underline-off rendering. `/tmp/opencode/pty_default_render.py` verified selected-link color, unselected-link underline, and status hints in the default theme. `/tmp/opencode/pty_theme_live_apply.py` verified theme switching applies immediately after Save. |
| Targeted e2e config wiring checks (ad-hoc, not committed) | PASS | `/tmp/opencode/e2e_config_wiring.py` ran the normal binary in pipeline mode with isolated XDG configs and a loopback HTTP server: default config blocked loopback (`blocked non-public address`); `allow_private_addresses=1` and `user_agent=ConfigUA/7` delivered the custom UA; `max_redirects=0` produced `HTTP 302`; `max_redirects=1` followed the redirect; `transfer_timeout=1` aborted a 5 s hanging response with `Timeout`. Note: `max_response_mb` live binary path is recorded separately below. |
| Response-size setting end-to-end | PARTIAL | Config parsing/saving is tested in `bare_regression`, and the response-size enforcement mechanism is tested there via `HttpClient::setMaxResponseBytes(4)` rejecting 5 bytes and `setMaxResponseBytes(5)` accepting 5 bytes. The binary path with `max_response_mb=1` against a >1 MiB loopback response was not completed because large loopback transfers stalled in this environment (see failure record). |
| Repeat relevant tests after corrections | PASS | Final source edits were followed by normal/warning rebuilds and tests, fresh ASAN and TSan builds/tests, and reruns of the PTY/e2e scripts listed above. |

### PASS 4 — Final audit

| Check | Status | Evidence |
| --- | --- | --- |
| No unrelated files were modified | PASS | `git status --short` lists only the expected modified source/header files, `CMakeLists.txt`, `tests/regression.cpp`, `README.md`, `ARCHITECTURE.md`, and `QUALITY.md`; untracked `PKGBUILD` remains intentionally local. |
| No functionality was accidentally removed | PASS | Diff review found no removed user-facing commands, settings fields, or modules; all existing regression tests and new tests pass. |
| No debug code remains | PASS | Search for `TODO/FIXME/XXX/HACK` and temporary debug prints found none; remaining `printf`/`snprintf`/`.tmp.XXXXXX`/`.part.XXXXXX` occurrences are intentional prompts, formatting, and documented temp-file templates. |
| No TODO placeholders were introduced as fake implementations | PASS | No placeholder functions or stubs were added. |
| No tests were disabled to obtain a successful result | PASS | `BARE_BUILD_TESTS=ON` builds and runs `bare_regression`; CTest reports `1/1` with no filters or skipped cases. |
| No warnings were hidden | PASS | Warning flags were supplied on the verification build command line with `-Werror`; no warning-suppression flags were added. |
| `git diff --check` is clean | PASS | `git diff --check` produced no whitespace errors. |
| No documentation claims exceed actual verification | PASS | Feature documentation matches implemented behavior; this file records partial/untested details below. |

### Failure handling record

| Event | Status | Exact command and actual result |
| --- | --- | --- |
| Missing dependencies prevented a check | NOT APPLICABLE | CMake found `PkgConfig`, `CURL`, `lexbor`, `ncursesw`, and `Threads`; all builds configured and linked successfully. |
| Compiler unavailable prevented a check | NOT APPLICABLE | GCC and Clang/clang-tidy were available; warning build, sanitizer builds, and clang-tidy completed. |
| `clang-tidy` invoked without check selection | PASS | An earlier bare invocation failed with `Error: no checks enabled.`; explicit `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` plus `--extra-arg=-std=c++20` ran over every `src/*.cpp`, producing 0 errors and 146 warnings. |
| Large loopback transfer for `max_response_mb=1` | NOT TESTED | A 1 MiB+ response from a Python loopback server stalled in this environment for both `bare` and the system `curl` CLI; a raw Python socket sending 100000 bytes also timed out at `curl` with 0 bytes received. The cap mechanism is verified in committed tests with a tiny threshold, and config parsing/saving is tested, but the configured 1 MiB live binary path was not completed. |
| Live public-origin to private-address redirect | PARTIAL | Direct private blocking is verified with the normal binary, an allowed loopback redirect succeeds, and the open-socket guard remains installed on the shared curl handle for redirects. No public origin returning a redirect to a private address was available for execution. |
| Interactive PTY paths under ASAN/UBSAN | NOT TESTED | PTY smoke checks ran against the normal build; ASAN/UBSAN/LSAN and TSan ran the committed `bare_regression` suite (ASAN/UBSAN/LSAN checks ncurses-free paths; TSan exercises the threaded loopback server). |
| PTY capture retries | PASS | A few ad-hoc PTY scripts produced truncated reads on the first attempt in this environment; reruns produced complete transcripts and all assertions passed. No code change was made for the transient read truncation. |

## Remaining planned improvements and known problems

- **Deep-nesting parser cost**: `parse_document` caps its own DOM walk at
  `max_depth = 256`, but Lexbor still builds and parses arbitrarily deep HTML,
  which can be O(n²) for pathological input. Planned: evaluate a depth/size
  guard before or around Lexbor parsing.
- **Charset transcoding**: HTTP pages are parsed as UTF-8 without decoding
  non-UTF-8 charsets declared by `Content-Type` or `<meta charset>`. Planned:
  inspect response headers/meta and transcode to UTF-8 before parsing.
- **Multi-line textarea UI**: form submission preserves newlines, but
  `tui_layout.cpp` displays a textarea as a single clipped line. Planned:
  multi-line editing/rendering.
- **File upload controls**: `multipart/form-data` text-field submission is
  implemented, but `<input type="file">` is still parsed as a text control and
  file parts are not uploaded. Planned: explicit file-input support if needed.
- **HTTP version fallback**: requesting HTTP/3 on a libcurl build without
  HTTP/3 support falls back to HTTP/1.1 in `apply_http_version()` without an
  explicit notice. Planned: detect/report unsupported version selection.
- **Button label width**: parser-side `displayWidth` counts UTF-8 code points
  rather than terminal columns for button labels; TUI layout recomputes width
  with `wcwidth`. Planned: use one display-width helper consistently.
- **Large-response end-to-end coverage**: add a committed, environment-stable
  test for the configured `max_response_mb` path (and reduce reliance on live
  loopback probes that can stall in this environment).
- **Automated interactive tests**: PTY settings/theme checks are ad-hoc scripts
  under `/tmp/opencode`; committed tests remain offline and non-interactive.
  Adding a small PTY harness would make visual/config-editor checks repeatable.
- **Static analysis cleanup**: decide whether to keep `#pragma once` and
  current enum widths, and address or explicitly suppress the remaining
  non-style `clang-tidy` findings with a checked-in analyzer configuration.
