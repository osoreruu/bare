# QUALITY.md

## Verification checklist

Status key: **PASS** — executed and passed; **FAIL** — executed and failed;
**PARTIAL** — only part of the check was executed or verified; **NOT TESTED** —
not executed; **NOT APPLICABLE** — genuinely irrelevant.

Revision audited: `0.2.4-dev` (tagged `0.2.4-dev` on top of `e7e29a5`),
including the protocol, response-formatting, test, and documentation changes.
Commands below were run from `/home/deferred/Projects/bare` unless an absolute
build directory is shown.

### PASS 1 — Audit and implementation

| Check | Status | Evidence |
| --- | --- | --- |
| Inspect the repository and the working-tree changes | PASS | Reviewed all modified files (`CMakeLists.txt`, `src/http.*`, `src/native.*`, `src/content.*`, `src/download.cpp`, `src/main.cpp`, `src/url.*`, `tests/regression.cpp`) and both documentation files. Untracked `PKGBUILD` and `lynx.invisible-island.net` were left unmodified and excluded from the commit. |
| Add URL helpers for the new protocols | PASS | `url_scheme`, `url_encode_component(value, preserve_slash)`, and `url_decode` are implemented in `src/url.cpp`; committed assertions cover scheme case folding, space/slash encoding, invalid percent escape preservation, and relative resolution for `gemini://` and `smb://`. |
| Expand libcurl-backed protocols safely | PARTIAL | `apply_http_protocols` allows `http,https,ftp,ftps,gopher,gophers,sftp,scp` (with legacy bitmask fallback); `CURLOPT_REDIR_PROTOCOLS_STR` remains `http,https`. `HttpClient` dispatches native schemes before curl and rejects POST for native/non-HTTP(S) schemes. Committed loopback fixtures verify FTP, Gopher, blocked FTP/Gopher, and FTP listing/text/download; SFTP/SCP page loads are verified ad hoc below, while positive FTPS/Gophers transfers are not tested. |
| Implement native `gemini://` with mandatory TLS verification | PASS | `src/native.cpp` performs non-blocking SSRF-checked connect, OpenSSL TLS 1.2+ with `SSL_VERIFY_PEER`, system trust paths, hostname/IP verification, and SNI. Committed TLS fixtures verify `20` gemtext/plain responses, `30` same-scheme redirects, redirect loop/limit errors, `5x` error mapping, binary handling, response-size cap, and untrusted-certificate rejection. |
| Implement native `spartan://`, `finger://`, `gopher://`, and response formatting | PASS | Spartan sends the `host path length` line plus percent-decoded query data, enforces same scheme/host/port redirects, and maps `4x`/`5x` errors; Finger sends the user line safely; committed loopback fixtures verify requests on the wire, redirects, cross-host rejection, Gopher menu/text parsing, and blocked-address behavior across native and libcurl paths. |
| Implement local `file://` browsing | PASS | `fetchFile` accepts only local hosts (`file:///...`, `file://localhost/...`), rejects userinfo/ports/remote hosts, handles regular files and sorted directory listings, preserves percent-encoded names, rejects NUL paths, and rejects non-regular entries. Committed tests verify HTML/plain/gemtext/binary file handling, parent/directory links, localhost support, missing files, remote/userinfo/port rejection, POST rejection, response-size cap, and directory-download refusal. |
| Implement optional `smb://` support | PARTIAL | `BARE_HAVE_SMB` compiles `fetchSmb` with libsmbclient context/auth callback, credential parsing, stat/open/read/opendir, directory listing, timeout, and preflight public-address resolution. Builds succeeded both with libsmbclient and with a pkg-config path excluding `smbclient`; the no-SMB build asserts the explicit unavailable error, while the SMB build tests blocked private hosts, missing host, connection-refused error mapping, and POST rejection. No live SMB server was available for file/directory transfer (NOT TESTED below). |
| Add protocol-aware response formatting and downloads | PARTIAL | `document_from_response` handles HTML, gemtext/Spartan headings/links/lists, Gopher menus, FTP/file/SMB listings, plain text, and binary placeholders with MIME inference. `download_url` streams native schemes through `native_fetch` with directory listing disabled and an idle transfer deadline while keeping the curl path/atomic `.part` cleanup. Committed tests cover raw binary Gemini download, a 1.25 s slow Gemini download with a 1 s idle timeout, FTP Unix/DOS listing rendering, file downloads/directory/missing cleanup, and FTP downloads; live SMB listing/file downloads are NOT TESTED below. |
| Handle Gemini `10`/`11` input prompts | PASS | Interactive mode loops up to two prompts, masks `11` input via `tuiPromptInput`, percent-encodes the response into a query with `build_get_target`, reports cancellation/required-input failures, and strips the query from the retained URL after sensitive input. Pipeline mode reports `input required`. Ad-hoc PTY test verified `10` query submission, masked `11` input with server response, Esc cancellation, and pipeline refusal. |
| Preserve security and persistence baselines | PASS | Default private-address blocking remains in both libcurl open-socket callback and native `getaddrinfo`/connect path; redirect restrictions, non-2xx rejection, 32 MiB page cap, timeouts, sanitized downloads, and atomic/rolled-back state writes remain. `file://` cannot open sockets; Gemini certificate rejection is a hard error. |
| Update documentation | PASS | `README.md` documents schemes, dependencies, security boundaries, download behavior, pipeline prompts, and test coverage; `ARCHITECTURE.md` documents `native`/`content` modules, protocol/security boundaries, ownership, data flow, and optional SMB build; this file records exact verification evidence and limitations. |

### PASS 2 — Independent self-review

| Check | Status | Evidence |
| --- | --- | --- |
| Review every modified source/header/document diff | PASS | Re-read complete diffs for URL helpers, HTTP/native/content/download/main changes, tests, and both documentation files. |
| Look for memory and lifetime bugs | PARTIAL | Reviewed `Transport`/OpenSSL ownership, `BufferedReader` references, SMB context/credential/handle lifetime, native sink lifetimes, and curl callback lifetimes. ASAN/UBSAN/LSAN regression passed; exhaustive interactive PTY paths were not run under sanitizers. |
| Look for incorrect assumptions | PASS | Checked Gemini status/redirect/input semantics, Spartan request/redirect rules, Finger CRLF validation, libcurl protocol/redirect options, `std::filesystem` local-file checks, MIME/extension fallback, and libsmbclient new-context API signatures against installed headers. Simplified the native connection-error branch and fixed an out-of-bounds read in DOS FTP-listing detection (`line[5]` now requires `line.size() > 5`), adding a short-line regression case. |
| Look for regressions | PASS | Normal, warning, no-SMB, ASAN/UBSAN/LSAN, and TSan builds all pass the full regression suite; existing HTTP/SSRF/cookie/form/parser/URL/persistence tests remain enabled and pass. |
| Look for missing error handling | PASS | Native connects, TLS handshakes/reads/writes, redirects, input prompts, size caps, timeouts, file errors, SMB API failures, and download write/close/rename failures return explicit errors and clean up temp files. Sensitive Gemini input is masked and removed from the retained URL status/history path. |
| Look for incorrect ownership | PASS | Native `Transport` owns fd/SSL state; `SmbContextGuard` owns the SMB context; file/directory handles close on all paths; `NativeBodySink` does not outlive `native_fetch`; `HttpClient` and `download_url` retain their existing single-owner cleanup rules. |
| Look for resource leaks | PARTIAL | ASAN/LSAN regression passed with leak detection; x509/SSL/context cleanup and temp-file removal were reviewed. Ad-hoc PTY/Python servers ran in separate processes and were not exhaustively leak-audited. |
| Look for security bypasses | PASS | Reviewed scheme dispatch, protocol allowlists, redirect restrictions, SSRF checks on direct and libcurl sockets, SMB all-address preflight plus documented TOCTOU limit, file host/userinfo/port validation, Gemini TLS verification, control-byte stripping in generated prompts/content, and download path sanitization. |
| Look for incomplete edge cases | PARTIAL | Remaining protocol and pre-existing limitations are listed under “Remaining planned improvements and known problems”, including untested live SMB transfer, untested positive FTPS/Gophers transfers, and libcurl SSH host-key behavior. |
| Look for unnecessary complexity | PASS | Additions stayed in focused `native`/`content` modules plus small hooks in `http`, `download`, `main`, and `url`; no speculative rewrite or new settings surface was introduced. |
| Look for tests that pass without testing intended behavior | PASS | Committed fixtures assert server-observed request lines/data blocks, URL query encoding, raw response bytes, certificate rejection, redirect targets, directory links, upload/download file bytes, temp-file cleanup, and no-SMB fallback behavior. Ad-hoc PTY assertions additionally check actual screen prompts/masking/query submission. |

### PASS 3 — Build and execution

| Check | Status | Evidence |
| --- | --- | --- |
| Final default build and regression tests | PASS | `cmake -S . -B /tmp/opencode/bare-normal -DBARE_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug && cmake --build /tmp/opencode/bare-normal -j4 && ctest --test-dir /tmp/opencode/bare-normal --output-on-failure` → `1/1` passed (4.06 s). |
| Final warning build (`-Werror`) and tests | PASS | `cmake -S . -B /tmp/opencode/bare-warn -DBARE_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Werror' && cmake --build ... && ctest ...` → built both targets with no diagnostics and `1/1` passed (4.10 s). |
| Release warning build (`-Werror`) and tests | PASS | Configured `/tmp/opencode/bare-release` with `-DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Werror'`; build succeeded and `1/1` passed (4.07 s). |
| Final no-SMB build (`-Werror`) and fallback tests | PASS | Configured `/tmp/opencode/bare-nosmb` with `PKG_CONFIG_LIBDIR=/tmp/opencode/pc-nosmb` (all `.pc` files except `smbclient.pc`), warning flags as above; build succeeded and `1/1` passed (3.99 s), including the `built without libsmbclient` assertion. |
| Sanitizer build and tests (ASAN/UBSAN/LSAN) | PASS | Rebuilt `/tmp/opencode/bare-asan` with `-fsanitize=address,undefined -fno-omit-frame-pointer -g`; `ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 ctest ...` → `1/1` passed (4.55 s), no sanitizer diagnostics. |
| Thread sanitizer build and tests | PASS | Rebuilt `/tmp/opencode/bare-tsan` with `-fsanitize=thread -fno-omit-frame-pointer -g -Wall -Wextra -Wpedantic`; `TSAN_OPTIONS='halt_on_error=1 second_deadlock_stack=1' ctest ...` → `1/1` passed (4.56 s), no diagnostics from threaded loopback/TLS server fixtures. |
| Static analysis | PARTIAL | `clang-tidy` 23.1.7 over all `src/*.cpp` with `-checks='-*,clang-analyzer-*,bugprone-*,performance-*,portability-*'` and `--extra-arg=-std=c++20`: 0 errors, 106 warnings (log `/tmp/opencode/clang-tidy-protocols.log`); `src/content.cpp` was rechecked after the final FTP DOS-listing bounds fix with its 2 warnings unchanged (log `/tmp/opencode/clang-tidy-content.log`). Findings are style/refactor suggestions (`bugprone-signed-bitwise`, `portability-avoid-pragma-once`, swappable-parameter notes, enum size, and similar); no analyzer errors. |
| Committed protocol/content regressions | PASS | Covers file files/listings/errors, Gemini TLS/redirects/status/input states/certificate rejection/binary/size cap/slow download, Spartan request body/redirect/error, Finger user/empty user, Gopher menu/text and blocked paths, FTP Unix/DOS listing/text/download/blocked, native download cleanup, SMB preflight/error/optional fallback, and content-formatting/URL assertions. Final rebuilds/tests were rerun after the FTP DOS-listing bounds fix and test addition. |
| Gemini input PTY and pipeline checks (ad-hoc) | PASS | `/tmp/opencode/pty_gemini_input.py` verified pipeline refusal (`Error: input required: Your name`), `10` prompt submitting `/ask?Ada%20Lovelace`, masked `11` password prompt with response and no plaintext in transcript/status, server-received `/secret?hunter2`, and Esc cancellation. Initial run exposed the query in the status bar; `main.cpp` was fixed to strip the query after sensitive input, then the script passed. |
| SFTP/SCP local OpenSSH checks (ad-hoc) | PASS | Local `sshd` fixture (`/tmp/opencode/ssh-test`, loopback port) with RSA key in a temporary `HOME`: final binary loaded the test file for both `sftp://deferred@127.0.0.1:...` and `scp://deferred@127.0.0.1:...` (`sftp hello`, exit 0), while `allow_private_addresses=0` returned `Error: blocked non-public address` (exit 1). |
| `file://` CLI pipeline checks (ad-hoc) | PASS | Final binary rendered local HTML/gemtext/directory listing as expected in pipeline mode and rejected `file://remotehost...` with `Error: file URLs must reference the local host` (exit 1). |
| FTPS/Gophers TLS checks (ad-hoc) | PARTIAL | `gophers://localhost:...` reached TLS and rejected the self-signed test certificate with `SSL peer certificate or SSH remote key was not OK`; no positive trusted `gophers://` or `ftps://` transfer was executed because libcurl did not honor the test trust environment and no trusted test endpoint was available. |
| SMB file/directory retrieval | NOT TESTED | No `smbd` server was available in the environment. Committed tests verify private-address blocking before network access, missing-host validation, connection-refused error mapping, POST rejection, and no-SMB fallback; live authentication/listing/read behavior remains unverified. |
| Live configured `max_response_mb` >1 MiB check | NOT TESTED | Committed tests verify the response-size cap with small Gemini/file thresholds and exact-boundary behavior; the prior environment's large loopback transfer stall prevented a live 1 MiB+ binary probe. |
| Existing TUI settings/theme PTY suite | PARTIAL | Existing TUI code was not modified in this revision, and committed text/layout tests pass; the Gemini protocol PTY script exercised interactive rendering and prompts, while the earlier settings/theme palette PTY scripts were not rerun. |

### PASS 4 — Final audit

| Check | Status | Evidence |
| --- | --- | --- |
| No unrelated files were modified | PASS | Commit contains only the expected modified/new source, test, build, and documentation files; untracked `PKGBUILD` remains intentionally local and `lynx.invisible-island.net` was not added. |
| No functionality was accidentally removed | PASS | Existing HTTP(S), form, cookie, settings, theme, history/bookmark, download, parser, and TUI code paths remain; all prior regression groups still run and pass. |
| No debug code remains | PASS | Search found no `TODO/FIXME/XXX/HACK` or temporary debug prints in `src`/`tests`; remaining `.tmp.XXXXXX`/`.part.XXXXXX` occurrences are intentional temp-file templates. |
| No TODO placeholders were introduced as fake implementations | PASS | No placeholder functions or stubs were added; unsupported SMB builds return an explicit unavailable error by design. |
| No tests were disabled to obtain a successful result | PASS | `BARE_BUILD_TESTS=ON` builds/runs `bare_regression` with no filters/skips; all new assertions remain enabled, including error-path assertions. |
| No warnings were hidden | PASS | Warning build uses `-Wall -Wextra -Wpedantic -Werror` with no suppression flags and completed cleanly; no-SMB warning build also completed cleanly. |
| `git diff --check` is clean | PASS | `git diff --check` reports no whitespace errors. |
| No documentation claims exceed actual verification | PASS | Feature documentation matches implementation; untested SMB live transfer, positive FTPS/Gophers, host-key behavior, and pre-existing limitations are explicitly recorded below. |

### Failure handling record

| Event | Status | Exact command and actual result |
| --- | --- | --- |
| Required dependencies missing | NOT APPLICABLE | CMake found `PkgConfig`, `CURL`, `OpenSSL`, `lexbor`, `ncursesw`, `Threads`, and `smbclient` for the normal build; the no-SMB verification intentionally hid only `smbclient.pc`. |
| Compiler/analyzer tooling unavailable | NOT APPLICABLE | GCC, CMake, OpenSSL CLI, and `clang-tidy` 23.1.7 were available and executed. |
| Initial Gemini password PTY check failed | PASS | First `/tmp/opencode/pty_gemini_input.py` run asserted `b"hunter2" not in data` and failed because the retained URL status bar showed `gemini://localhost:.../secret?hunter2`. Fixed `load_page` to strip the query from the retained URL after a sensitive prompt; rerun passed all pipeline/PTY assertions. |
| Initial no-SMB compile risk for unused helper | PASS | `allAddressesPublic` was guarded inside `#ifdef BARE_HAVE_SMB` before final builds; the `PKG_CONFIG_LIBDIR=/tmp/opencode/pc-nosmb` verification build completed with `-Werror`. |
| FTP DOS-listing short-line out-of-bounds read | PASS | Review found `parseFtpListing` accessed `line[5]` after checking only `line.size() > 2`. Fixed to require `line.size() > 5`, added a `"1-x"`/DOS-listing regression case, and reran normal, warning, no-SMB, ASAN/UBSAN, and TSan builds/tests successfully. |
| Live SMB server unavailable | NOT TESTED | No `smbd` binary/server was installed; only preflight, error mapping, and optional-build behavior could be executed. |
| Positive FTPS/Gophers fixture trust | NOT TESTED | libcurl did not trust the self-signed test CA through the test environment; `gophers://` TLS rejection was observed, but no positive trusted FTPS/Gophers transfer was completed. |
| Response-size setting live 1 MiB+ probe | NOT TESTED | The committed cap tests use tiny thresholds; the larger live loopback probe previously stalled in this environment and was not completed. |
| Interactive PTY paths under sanitizers | NOT TESTED | ASAN/UBSAN/LSAN and TSan ran the committed regression suite and threaded fixtures; ad-hoc PTY scripts ran against the normal binary. |

## Remaining planned improvements and known problems

- **SMB live coverage and TOCTOU**: validate real authentication, file downloads, and directory listings against an SMB server; consider tightening the preflight-to-connect window or documenting it further if libsmbclient cannot accept a pre-connected socket.
- **FTPS/Gophers positive coverage**: add trusted TLS fixtures once a configurable CA path or test trust store is available, so positive `ftps://` and `gophers://` paths are exercised end to end.
- **SFTP/SCP host-key policy**: libcurl/libssh2 currently accepts host keys without application-level `known_hosts` enforcement in this configuration. Planned: explicit known-hosts verification with a clear user-facing diagnostic.
- **FTP listing heuristic**: FTP directory rendering recognizes common Unix and DOS listings; unusual server formats or MLSD-only listings fall back to plain text.
- **Deep-nesting parser cost**: `parse_document` caps its own DOM walk at `max_depth = 256`, but Lexbor still builds and parses arbitrarily deep HTML, which can be O(n²) for pathological input.
- **Charset transcoding**: text and HTML responses are treated as UTF-8 without decoding non-UTF-8 charsets declared by `Content-Type`, MIME meta, or `<meta charset>`.
- **Multi-line textarea UI**: form submission preserves newlines, but `tui_layout.cpp` displays a textarea as a single clipped line.
- **File upload controls**: `multipart/form-data` text-field submission is implemented, but `<input type="file">` is parsed as a text control and file parts are not uploaded.
- **HTTP version fallback**: requesting HTTP/3 on a libcurl build without HTTP/3 support falls back to HTTP/1.1 in `apply_http_version()` without an explicit notice.
- **Button label width**: parser-side `displayWidth` counts UTF-8 code points rather than terminal columns for button labels; TUI layout recomputes width with `wcwidth`.
- **Automated interactive tests**: Gemini input checks and protocol probes currently use ad-hoc scripts under `/tmp/opencode`; adding a small committed PTY harness would make interactive checks repeatable.
- **Static analysis cleanup**: decide whether to keep `#pragma once` and current enum widths, and address or explicitly suppress remaining non-style `clang-tidy` findings with a checked-in analyzer configuration.
