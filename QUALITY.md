# QUALITY.md

## Verification checklist

Status key: **PASS** — executed and passed; **FAIL** — executed and failed;
**PARTIAL** — only part of the check was executed or verified; **NOT TESTED** —
not executed; **NOT APPLICABLE** — genuinely irrelevant.

Revision audited: commit `c414e00f7775481e997dcb0f6e10c8121c0966cf`
(`0.2.0-dev security and stability fixes`). Commands below were run from
`/home/deferred/Projects/bare` unless an absolute build directory is shown.

### PASS 1 — Initial audit

| Check | Status | Evidence |
| --- | --- | --- |
| Inspect the complete repository | PASS | Read all `src/*.cpp`, `src/*.h`, `CMakeLists.txt`, `tests/regression.cpp`, `README.md`, `PKGBUILD`, and the final diff `41de4ce..HEAD`. |
| Identify actual defects, architectural weaknesses, security problems and missing tests | PASS | Identified parser recursion/control-character issues, URL/form GET bugs, HTTP protocol/response-cap gaps, unsafe download temp handling, non-atomic state writes, UTF-8 TUI width/cursor bugs, and missing regression tests. |

### PASS 2 — Implementation

| Check | Status | Evidence |
| --- | --- | --- |
| Fix the discovered issues | PASS | Fixes are in `c414e00` across parser, URL, forms, HTTP, download, state files, TUI, and tests. |
| Implement the required improvements | PASS | Added `src/file_io.{h,cpp}` atomic writer, HTTP/download timeout options, password masking, protocol allowlists, and `tests/regression.cpp`. |
| Add regression tests | PASS | `bare_regression` is wired through `-DBARE_BUILD_TESTS=ON`; `ctest` reports `1/1` passed. |

### PASS 3 — Independent self-review

| Check | Status | Evidence |
| --- | --- | --- |
| Review every modified file again as if another developer had written it | PASS | Re-read the full final diff, every modified header/implementation, and the new documentation files during this final pass. |
| Look specifically for new memory bugs | PARTIAL | Reviewed `mkstemp`/`fdopen`/`fclose`, curl callbacks, Lexbor lifetime, and vector/string indexing; ASAN/UBSAN regression passed. Full interactive PTY paths were not rerun under sanitizers. |
| Look specifically for incorrect assumptions | PASS | Checked URL base/query/fragment handling, form indices, display columns, UTF-8 byte offsets, and curl return-value assumptions against tests and implementation. |
| Look specifically for regressions | PASS | `bare_regression` passed after the changes (`1/1`); earlier targeted parser, URL, persistence, download, HTTP-cap, and TUI probes also passed. |
| Look specifically for missing error handling | PARTIAL | Config save failures are surfaced through the settings screen; bookmark/history `save()` return values are still ignored by their callers (documented below). |
| Look specifically for incorrect ownership | PASS | Confirmed RAII/cleanup for `CURL *`, Lexbor parser/document, `Tui`/ncurses, `FILE *`/fd, and temp files; ASAN/LSAN regression reported no leaks. |
| Look specifically for resource leaks | PARTIAL | ASAN/LSAN regression passed with `detect_leaks=1`; interactive TUI/PTY paths were not exhaustively run under leak detection in this pass. |
| Look specifically for security bypasses | PASS | Re-checked HTTP(S)-only protocols, redirect protocol restriction, response cap, control-character stripping, filename sanitization, and password prompt masking; regression tests cover protocol rejection, control stripping, and URL/form edge cases. |
| Look specifically for incomplete edge-case handling | PARTIAL | Remaining edge cases are listed under “Remaining planned improvements and known problems”. |
| Look specifically for unnecessary complexity | PASS | Fixes stayed within existing modules; no speculative rewrite or new framework was introduced. |
| Look specifically for tests that pass without testing the intended behavior | PARTIAL | `tests/regression.cpp` asserts parser/control, URL, TUI text, file I/O, download protocol/filename, and persistence behavior. HTTP response-cap, timeout, password-mask, and full interactive flows are not all covered by committed regression assertions. |

### PASS 4 — Build and execution

| Check | Status | Evidence |
| --- | --- | --- |
| Normal build | PASS | `cmake -S /home/deferred/Projects/bare -B /tmp/opencode/bare-normal -DBARE_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic' && cmake --build /tmp/opencode/bare-normal -j 2` completed with no warnings; `cmake --build build -j 2` also passed. |
| Regression tests | PASS | `ctest --test-dir /tmp/opencode/bare-normal --output-on-failure` → `1/1 Test #1: bare_regression ... Passed` (0.05 s). |
| Sanitizer build where supported | PASS | Configured `/tmp/opencode/bare-asan` with `-DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'`; both targets built successfully. |
| Tests under sanitizers | PASS | `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest --test-dir /tmp/opencode/bare-asan --output-on-failure` → `1/1` passed (0.12 s), no sanitizer diagnostics. |
| Static analysis where available | PARTIAL | `clang-tidy` 23.1.7 run over all `src/*.cpp` with `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` and `--extra-arg=-std=c++20`: 0 errors, 142 warnings (mostly `portability-avoid-pragma-once`, `performance-enum-size`, `bugprone-easily-swappable-parameters`, and `bugprone-signed-bitwise`; also branch-clone, empty-catch, implicit-widening, signed-char, and `clang-analyzer-security.ArrayBound` warnings). Warnings were reviewed but not all style findings were changed. |
| Repeat the relevant tests after every correction | PARTIAL | Build and regression tests were repeated after the final timeout/version changes; not every individual historical edit has a preserved per-edit log. |

### PASS 5 — Final audit

| Check | Status | Evidence |
| --- | --- | --- |
| No unrelated files were modified | PASS | `git diff --name-only 41de4ce..HEAD` lists only version, README, source fixes, new `file_io` files, and `tests/regression.cpp`; untracked files are only the deliberately local `PKGBUILD` and the new docs. |
| No functionality was accidentally removed | PASS | Diff review found no removed user-facing commands or modules; regression tests pass and README commands remain intact. |
| No debug code remains | PASS | Search for `TODO/FIXME/XXX/HACK` found no placeholders (only `.tmp.XXXXXX` templates); the only `printf`/`fprintf` uses are intentional prompts, error output, and the regression status line. |
| No TODO placeholders were introduced as fake implementations | PASS | No TODO/FIXME placeholder functions or stubs were added. |
| No tests were disabled to obtain a successful result | PASS | `BARE_BUILD_TESTS=ON` enabled `bare_regression`; CTest ran `1/1` with no filtered or skipped test. |
| No warnings were hidden | PASS | Warning flags were added on the command line for the verification build and produced no compiler warnings; no suppression flags were added to the repository. |
| No documentation claims exceed actual verification | PARTIAL | `README.md`, `ARCHITECTURE.md`, and this file state implemented behavior and explicitly mark untested/partial areas; some behavior (timeout timing, full PTY suite under sanitizers) remains only partially verified. |

### Failure handling record

| Event | Status | Exact command and actual result |
| --- | --- | --- |
| Missing dependency prevented a check | NOT APPLICABLE | CMake found `PkgConfig`, `CURL 8.24.0`, `lexbor 3.0.1`, and `ncursesw 6.6.20251230`; no dependency failure occurred. |
| Compiler unavailable prevented a check | NOT APPLICABLE | Both `g++ 16.2.1` and `clang++ 23.1.7` were available and used. |
| `clang-tidy` invoked without check selection | PASS | Initial `clang-tidy -p /tmp/opencode/bare-tidy src/*.cpp --quiet` failed with `Error: no checks enabled.`; reran with explicit `-checks=...` and `--extra-arg=-std=c++20`, producing 0 errors and 142 warnings. |
| Large HTTP response tested over real loopback socket | NOT TESTED | Environment limitation: a local Python server returning 33 MiB stalled for plain curl and bare. Exact probes: `timeout 10 curl -sS --noproxy '*' -o /dev/null -w 'http=%{http_code} size=%{size_download}\n' http://127.0.0.1:38085/` timed out (`curl_rc=124`); `timeout 35 /tmp/opencode/bare-normal/bare http://127.0.0.1:38084/` returned `Error: Timeout was reached` after 30 s. The 32 MiB cap in `src/http.cpp` was not end-to-end verified through a large live socket; smaller loopback pages (12 bytes) fetched successfully. |
| Interactive PTY suite under sanitizers | NOT TESTED | The committed test suite (`bare_regression`) ran under ASAN/UBSAN; the earlier ad-hoc PTY scripts lived in `/tmp/opencode` and were not available/rerun in this final pass. |
| Timeout behavior against a hanging server | NOT TESTED | No committed test starts a server that accepts a connection and never responds; timeout options were verified by build/code review and the separate large-payload probe above only reached the 30 s transfer timeout. |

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
- **Persistence error reporting**: `Bookmarks::save()` and `History::save()`
  ignore `write_file_atomic()` failures, so the UI cannot tell the user that a
  delete/add was not persisted. Planned: return status and show a notice.
- **HTTP version fallback**: requesting HTTP/3 on a libcurl build without
  HTTP/3 support falls back to HTTP/1.1 in `apply_http_version()` without an
  explicit notice. Planned: detect/report unsupported version selection.
- **Button label width**: parser-side `displayWidth` counts UTF-8 code points
  rather than terminal columns for button labels; TUI layout recomputes width
  with `wcwidth`. Planned: use one display-width helper consistently.
- **Regression coverage**: add committed tests for the HTTP response cap,
  hanging-server timeouts, password mask input, and interactive PTY flows.
- **Static analysis cleanup**: decide whether to keep `#pragma once` and
  current enum widths, and address or explicitly suppress the remaining
  non-style `clang-tidy` findings with a checked-in analyzer configuration.
