# QUALITY.md

## Verification checklist

Status key: **PASS** — executed and passed; **FAIL** — executed and failed;
**PARTIAL** — only part of the check was executed or verified; **NOT TESTED** —
not executed; **NOT APPLICABLE** — genuinely irrelevant.

Revision audited: `0.2.2-dev` (commit tagged `0.2.2-dev` on top of `6219667`),
including the latest source, test, and documentation changes.
Commands below were run from `/home/deferred/Projects/bare` unless an absolute
build directory is shown.

### PASS 1 — Audit and defect discovery

| Check | Status | Evidence |
| --- | --- | --- |
| Inspect the repository and the working-tree changes | PASS | Read all modified modules (`http`, `download`, `parser*`, `forms`, `config`, `history`, `bookmarks`, `main`, `tui*`), `CMakeLists.txt`, `tests/regression.cpp`, `README.md`, and `ARCHITECTURE.md`. |
| Identify defects and missing functionality | PASS | Found that HTTP 404/500 were treated as successful fetches/downloads, no SSRF address policy existed, the low-speed timeout option used the wrong C type, bookmark/history saves ignored errors and could leave memory/disk inconsistent, history recording had no toggle, and forms lacked `select multiple`, external `form="id"`, and `multipart/form-data`/`text/plain` submission. |

### PASS 2 — Implementation

| Check | Status | Evidence |
| --- | --- | --- |
| Treat non-2xx HTTP responses as errors | PASS | `HttpClient::perform` rejects final status outside 2xx (`status_code == 0` remains allowed for HTTP/0.9); `download_url` rejects non-2xx and reports `HTTP <code>`. Regression tests assert 404 and 500 failures for pages and downloads, and a live `bare https://httpbin.org/status/404` / `500` probe returned exit code 1 with `Error: HTTP 404` / `Error: HTTP 500` and no stdout. |
| Add SSRF protection | PASS | Added IPv4/IPv6 public-address classification and an `CURLOPT_OPENSOCKETFUNCTION` guard used by both `HttpClient` and `download_url`. Regression tests cover private, loopback, link-local/metadata, CGNAT, multicast, documentation, IPv4-mapped/NAT64/6to4/Teredo and non-global IPv6 policy cases; a default client/server test confirms the loopback server receives zero connections; the real binary against `http://127.0.0.1:9/` exits 1 with `Error: blocked non-public address`. |
| Protect redirects with the same guard | PARTIAL | The guard is installed on the persistent curl handle so each connection, including redirect hops, uses the same open-socket callback. Regression tests verify an allowed loopback redirect succeeds, but a live public-origin redirect to a private address was not executed because no public test origin is available to the suite. |
| Finish timeout handling and verification | PASS | Fixed `CURLOPT_LOW_SPEED_TIME` to pass a `long`; added configurable `HttpClient::setTimeouts` and `DownloadOptions` timeouts. Regression tests hit a local hanging server and assert a timeout error in under 5 s for both page fetch and download, with no downloading file or temp file left behind. Defaults remain 10 s connect / 30 s transfer for pages and 10 s connect / 30 s low-speed for downloads. |
| Report bookmark/history save failures without corrupting state | PASS | `Bookmarks` and `History` mutations now return success/failure, roll back in-memory changes on failed save, and expose `lastError()`. Regression tests force save failures by replacing the state files with directories and verify rollback plus non-empty errors. Ad-hoc PTY checks confirm the TUI shows `Bookmark not saved:` and `History not saved:` notices. |
| Add settings toggle for history recording | PASS | Added `Config::save_history` (default true, `save_history=1/0` in config), `History::setEnabled`, settings checkbox (`Space`/arrows toggle), and wiring in `main`/`tui_show`. Regression tests cover config parsing/saving and `History` disabled/enabled behavior; PTY tests verify the settings checkbox persists `save_history=0` and that end-to-end page loads record history when enabled, do not record when disabled, and display a notice when initial-load history saving fails. |
| Complete forms support | PASS | Added `select multiple` parsing, selected-index storage, TUI multi-select dialog and rendering, external `form="id"` pre-scan/association, and multipart/text-plain/urlencoded `FormSubmission` bodies and content types passed through `TuiAction` to `HttpClient::post`. Regression tests assert external form association (including forward references and orphan controls), multiple selected options, multipart boundaries/escaping, textarea newline preservation, and POST content-type/body transmission. An ad-hoc PTY harness exercised the multi-select dialog and produced a multipart POST action containing the chosen option and submit button. |
| Update documentation | PASS | `README.md` describes HTTP status rejection, SSRF policy, timeouts, persistence error handling, history toggle, forms features, settings, and test coverage. `ARCHITECTURE.md` documents the new modules/data flow. This file records exact verification evidence and remaining limitations. |

### PASS 3 — Independent self-review

| Check | Status | Evidence |
| --- | --- | --- |
| Review every modified source/header/document diff | PASS | Re-read the complete diffs for HTTP/download guards, parser/form changes, persistence, TUI wiring, tests, and documentation. |
| Look for memory and lifetime bugs | PARTIAL | Reviewed curl callback contexts/guards, header list cleanup, socket callback bounds (`addrlen`/family), multipart construction, and TUI indexing. ASAN/UBSAN/LSAN regression passes; ncurses PTY smoke paths were run with the normal binary, not under sanitizers. |
| Look for incorrect assumptions | PASS | Checked libcurl `CURLINFO_RESPONSE_CODE` behavior (including HTTP/0.9 code 0), `CURLOPT_OPENSOCKETFUNCTION` address layout, form index/ID preservation across external attributes, selected-option/value alignment, and content-type propagation for GET vs POST. |
| Look for regressions | PASS | Warning build, default build, normal regression, sanitizer regression, targeted PTY smokes, and live status/SSRF probes all pass. |
| Look for missing error handling | PASS | Config save validation remains; bookmark/history saves now fail loudly and roll back; download checks HTTP status, write/close failures, timeout, protocol, and rename errors; HTTP checks too-large/no-memory/timeout/status/blocked errors. |
| Look for incorrect ownership | PASS | `HttpClient` owns its curl handle; temporary `CURL *` and `curl_slist` are released; `WriteContext` and `PrivateNetworkGuard` are stack objects valid for the perform call; `FILE *`/fd are closed before temp removal or rename. |
| Look for resource leaks | PARTIAL | ASAN/LSAN regression passed with `detect_leaks=1`; interactive PTY paths were not exhaustively run under leak detection. |
| Look for security bypasses | PASS | Reviewed address classification and guard placement before socket creation for page loads, redirects, and downloads; protocol allowlists remain HTTP(S)-only; response cap, control-character stripping, HTML parsing, filename sanitization, and password masking remain intact. No bypass found in review; live redirect coverage is separately noted as partial. |
| Look for incomplete edge cases | PARTIAL | Remaining edge cases are listed under “Remaining planned improvements and known problems”. |
| Look for unnecessary complexity | PASS | Changes stayed within existing modules and patterns; one helper (`build_form_submission`) extends the existing form builder, and tests use a small in-process loopback server. |
| Look for tests that pass without testing intended behavior | PASS | Assertions check observable results (HTTP status/error/file absence, connection count, rollback contents, multipart bodies/content types, config bytes, PTY action files/screen notices). The response cap is live-tested through the socket path using a lowered threshold; the full 32 MiB payload is separately disclosed as untested below. |

### PASS 4 — Build and execution

| Check | Status | Evidence |
| --- | --- | --- |
| Normal warning build | PASS | `cmake -S . -B /tmp/opencode/bare-normal -DBARE_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic' && cmake --build /tmp/opencode/bare-normal -j 2` completed with no compiler warnings; `cmake --build build -j 2` also passed. |
| Regression tests | PASS | `ctest --test-dir /tmp/opencode/bare-normal --output-on-failure` → `1/1 Test #1: bare_regression ... Passed` (2.17 s). Tests cover parser/form advanced features, URL, TUI text, atomic file I/O, download protocol/filename cleanup, HTTP status codes, SSRF address policy/direct blocking, response cap threshold, POST headers/bodies, hanging-server timeouts for HTTP and download, config history toggle, and bookmark/history save-failure rollback. |
| Sanitizer build where supported | PASS | `/tmp/opencode/bare-asan` configured with `-DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'`; both targets build successfully. |
| Tests under sanitizers | PASS | `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest --test-dir /tmp/opencode/bare-asan --output-on-failure` → `1/1` passed (2.30 s), no sanitizer diagnostics. |
| Static analysis where available | PARTIAL | `clang-tidy` 23.1.7 run over all `src/*.cpp` with `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` and `--extra-arg=-std=c++20`: 0 errors, 141 warnings. Breakdown: 63 `portability-avoid-pragma-once`, 41 `bugprone-signed-bitwise`, 15 `performance-enum-size`, 15 `bugprone-easily-swappable-parameters`, 2 `bugprone-branch-clone`, and one each of `performance-use-std-move`, `performance-unnecessary-copy-initialization`, `performance-inefficient-vector-operation`, `bugprone-signed-char-misuse`, and `bugprone-empty-catch`. The earlier `clang-analyzer-security.ArrayBound` warning was removed by using `strchr` for newline trimming; remaining warnings were reviewed and not all style findings were changed. |
| Targeted PTY smoke checks (ad-hoc, not committed) | PASS | Three temporary Python PTY scripts under `/tmp/opencode` ran against isolated `XDG_CONFIG_HOME`/`XDG_STATE_HOME`/`HOME`: `pty_smoke_tests.py` verified the settings history toggle writes `save_history=0`, and a multi-select dialog selection produces a multipart submit action (`name="s"` → `b`, plus `go=Send`) with the chosen option only; `pty_error_notices.py` verified `Bookmark not saved:` and `History not saved:` notices in the TUI; `pty_history_toggle.py` ran `https://example.com/` end-to-end and verified history is not written when disabled, is written when enabled, and an initial-load history save failure shows `History not saved:`. These scripts are verification artifacts, not committed tests; the committed suite remains offline/self-contained. |
| Repeat relevant tests after corrections | PARTIAL | Final normal/sanitizer builds and tests were rerun after the last source edit; not every historical intermediate edit has a preserved per-edit log. |

### PASS 5 — Final audit

| Check | Status | Evidence |
| --- | --- | --- |
| No unrelated files were modified | PASS | `git status --short` lists only the expected modified source/header files, `CMakeLists.txt`, `tests/regression.cpp`, `README.md`, `ARCHITECTURE.md`, and `QUALITY.md`; untracked `PKGBUILD` remains intentionally local and untouched. |
| No functionality was accidentally removed | PASS | Diff review found no removed user-facing commands or modules; all existing tests and new tests pass. |
| No debug code remains | PASS | Search for `TODO/FIXME/XXX/HACK` and temporary server debug prints found none; remaining `printf`/`snprintf`/`.tmp.XXXXXX`/`.part.XXXXXX` occurrences are intentional prompts, formatting, and documented temp-file templates. |
| No TODO placeholders were introduced as fake implementations | PASS | No placeholder functions or stubs were added. |
| No tests were disabled to obtain a successful result | PASS | `BARE_BUILD_TESTS=ON` builds and runs `bare_regression`; CTest runs `1/1` with no filters or skipped cases. |
| No warnings were hidden | PASS | Warning flags were supplied on the verification build command line and produced no compiler warnings; no warning-suppression flags were added. |
| `git diff --check` is clean | PASS | `git diff --check` produced no whitespace errors. |
| No documentation claims exceed actual verification | PASS | Feature documentation matches implemented behavior; this file explicitly records partial/untested details below (public-to-private redirect live test, full 32 MiB live payload, sanitizer coverage of ncurses PTY paths). |

### Failure handling record

| Event | Status | Exact command and actual result |
| --- | --- | --- |
| Missing dependencies prevented a check | NOT APPLICABLE | CMake found `PkgConfig`, `CURL`, `lexbor`, `ncursesw`, and `Threads`; all builds configured and linked successfully. |
| Compiler unavailable prevented a check | NOT APPLICABLE | GCC and Clang/clang-tidy were available; warning build, sanitizer build, and clang-tidy completed. |
| `clang-tidy` invoked without check selection | PASS | An earlier bare invocation failed with `Error: no checks enabled.`; explicit `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` plus `--extra-arg=-std=c++20` ran over every `src/*.cpp`, producing 0 errors and 141 warnings. |
| Full 33 MiB live loopback transfer | NOT TESTED | The final suite verifies the live response-cap path with `client.setMaxResponseBytes(4)` (rejects 5-byte body) and `setMaxResponseBytes(5)` (accepts exact size). The default 32 MiB full-size payload was not transmitted because an earlier 33 MiB loopback probe stalled in this environment. |
| Live public-origin to private-address redirect | PARTIAL | Direct private blocking is verified with zero server accepts; an allowed loopback redirect succeeds; the open-socket guard is installed on the same curl handle for redirects. No public origin returning a redirect to a private address was executed. |
| Interactive PTY paths under ASAN/UBSAN | NOT TESTED | PTY smoke checks ran against the normal build; ASAN/UBSAN/LSAN ran the committed `bare_regression` suite, which does not initialize ncurses. |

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
- **Regression coverage**: committed tests now cover HTTP status handling,
  SSRF address policy/direct blocking, response-cap enforcement, hanging-server
  timeouts, POST headers/bodies, advanced forms, persistence rollback, and the
  history config toggle. Remaining ideas: a live public-to-private redirect
  fixture, full-size 32 MiB transfer, and committed automated ncurses PTY tests.
- **Static analysis cleanup**: decide whether to keep `#pragma once` and
  current enum widths, and address or explicitly suppress the remaining
  non-style `clang-tidy` findings with a checked-in analyzer configuration.
