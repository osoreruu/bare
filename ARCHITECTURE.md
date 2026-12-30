# Architecture

`bare` is a single-process C++20 terminal browser (with an optional managed
`tor` child process) that `main.cpp` wires together. The session state drives a
small set of independent modules: networking, Tor process/bridge management,
response formatting, HTML extraction, persistence, and ncursesw UI. The same
response formatter and extraction code are used for interactive pages and
non-interactive pipeline output.

## Major modules

| Module | Responsibility | Main dependencies |
| --- | --- | --- |
| `main.cpp` | Process wiring, config-driven `HttpClient`/download setup for both interactive and pipeline modes, `TorManager` ownership (`ensureRunning` before HTTP(S)/`tor://` loads and downloads, `stop` when Tor is disabled), interactive/non-interactive mode selection, navigation loop, back stack, GET target cleanup, Gemini input prompt loop, action dispatch. | All public module headers, libcurl global init, POSIX tty check. |
| `http.{h,cpp}` | `HttpClient`: one persistent libcurl easy handle for HTTP(S), FTP(S), SFTP/SCP, and Gopher(S) page GET (POST only for HTTP/HTTPS), cookies, redirects, HTTP version selection, protocol allowlists narrowed by configured protocol settings (HTTP/HTTPS redirects only), disabled-scheme rejection before transport, `.onion`/`tor://` Tor gating and routing through `socks5h://`, non-2xx HTTP status rejection, SSRF socket guard for public addresses (loopback exception only for an active Tor SOCKS connection), configurable User-Agent/redirect limit/timeouts, response size cap (32 MiB default), MIME capture, and dispatch for native schemes. | libcurl, POSIX sockets for the open-socket callback, `native`, `protocols`, `url`. |
| `tor.{h,cpp}` | `TorManager` and Tor helpers: distro install hints from `/etc/os-release`; obfs4 bridge-line normalization/validation; Moat JSON parsing for raw bridge lines and bridge objects; `torrc` generation (`DataDirectory`, `SocksPort`, `Log notice file`, `ClientOnly 1`, `AvoidDiskWrites 1`, `ClientTransportPlugin obfs4 exec ...`, `UseBridges`/`Bridge`; bridge mode `off` emits `UseBridges 0` and skips `obfs4proxy`); on-demand local `tor -f torrc` spawn with listener readiness polling and fresh `Bootstrapped 100%` log detection, reuse of an already open SOCKS5 listener (verified with an unauthenticated SOCKS5 greeting), signature-based restart, and child stop; Moat auto-bridge HTTPS request cached in `$XDG_CONFIG_HOME/bare/tor/auto-bridges` with fallback to configured manual bridges; bounded sanitized log tails in errors. | libcurl, POSIX fork/exec/signals/sockets, `file_io`, `config`. |
| `native.{h,cpp}` | Native protocol clients for `gemini://` (OpenSSL TLS, default 1965), `spartan://` (TCP, default 300), `finger://` (TCP, default 79), `file://` (local regular files and directory listings), and optional `smb://` via libsmbclient. Parses native URLs, resolves hosts and checks every resolved address against the public-address guard before connecting, streams bodies with response-size caps and timeouts, applies directory-listing and hidden-file display options, and enforces native redirect rules. | OpenSSL, POSIX sockets/`getaddrinfo`, optional libsmbclient, `http` address predicate, `url`, `content`. |
| `content.{h,cpp}` | Converts response bytes and MIME type into a renderable `Document`: charset decoding for non-UTF-8 bodies, Lexbor HTML parsing, gemtext/Spartan rendering with links, Gopher menu rendering, FTP/file/SMB directory-listing HTML (FTP listing interpretation gated by `ContentOptions`), plain-text preformatted rendering, binary-content placeholders, and MIME inference when a protocol supplies no content type. | Lexbor via `parser`, `url`, `charset`. |
| `charset.{h,cpp}` | Charset detection and conversion for response bodies: `Content-Type` charset, BOM, HTML/XML meta charset, UTF-8 validation, and uchardet detection; non-UTF-8 bodies are converted to UTF-8. Binary bodies with NUL bytes are left untouched. | ICU (ucnv), uchardet. |
| `download.{h,cpp}` | `download_url` and `suggested_filename`: streaming file download to a unique `.part.XXXXXX` file, protocol enablement check before temp-file creation, `.onion`/`tor://` gating and `socks5h://` routing from `DownloadOptions`, SSRF socket guard for libcurl protocols, native fetch dispatch for native schemes, HTTP status checks, configurable timeout/stall/redirect/User-Agent options, protocol checks, safe filename generation, atomic rename. Native downloads stream through `native_fetch` without the page response cap and use an idle transfer deadline. | libcurl, POSIX `mkstemp`/`fdopen`/sockets, `http` protocol/version/guard helpers, `native`, `protocols`, `url`. |
| `parser.{h,cpp}`, `parser_internal.h`, `parser_helpers.*`, `parser_controls.cpp` | Parse raw HTML with Lexbor into a `Document`: readable text, byte-offset links/anchors, forms and form controls. Pre-scans forms and IDs for external `form="id"` association, records multiple-select state, caps DOM traversal at 256 levels, and removes control characters from extracted text/attributes. | Lexbor HTML/dom APIs. |
| `forms.{h,cpp}` | Build form submissions (`FormSubmission` body plus content type) from `Document` controls: URL-encoded, `multipart/form-data`, and `text/plain`; respects disabled controls, radio/checkbox state, single/multiple selects, activated submit buttons, and external form association. | `parser` data types. |
| `url.{h,cpp}` | Normalize user-entered addresses, resolve relative links (paths, queries, fragments, dot segments), split URL fragments, extract schemes, detect `.onion` hosts (userinfo/port/case/trailing-dot aware), rewrite `tor://` to `http://`, and percent-encode/decode components. | C++ standard library only. |
| `normalizer.{h,cpp}` | Clean pipeline text: remove CR/tab and collapse more than two consecutive newlines. | C++ standard library. |
| `entities.{h,cpp}` | Auxiliary HTML-entity decoding helper. Current browser flow relies on Lexbor's built-in HTML5 entity parsing; this helper is not on the main page path. | Lexbor. |
| `file_io.{h,cpp}` | `write_file_atomic`: create parent directories, write content to a unique temporary file in the target directory, close it, and rename over the destination; removes temporary files on failure. | POSIX file APIs, `std::filesystem`. |
| `resource.{h}` | RAII guards for raw fds, temporary paths, stdio streams, and `addrinfo` results, used by `file_io`, `download`, `native`, and Tor socket helpers. | `unistd.h`, `cstdio`, `netdb.h`. |
| `config.{h,cpp}` | `Config`: load/save and validate settings (`homepage`, `download_dir`, `user_agent`, `history_limit`, `save_history`, `http_version`, `connect_timeout`, `transfer_timeout`, `max_response_mb`, `max_redirects`, `allow_private_addresses`, Tor keys (`tor_enabled`, `tor_proxy_host`, `tor_proxy_port`, `tor_bridge_mode` (`off`/`auto`/`manual`), `tor_manual_bridges` with `\n` newline escaping), protocol family toggles (`enable_ftp`, `enable_sftp`, `enable_gopher`, `enable_gemini`, `enable_spartan`, `enable_finger`, `enable_file`, `enable_smb`), `directory_listing`, `show_hidden_files`, `theme`, color overrides (`link_color`, `fragment_color`, `control_color`, `accent_color`, `selection_fg`, `selection_bg`, `status_fg`, `status_bg`), `show_logo`, `underline_links`, `status_hints`, `tab_width`, `page_width`) under `$XDG_CONFIG_HOME/bare/config` or `~/.config/bare/config`; writes defaults on first run. | `file_io`, `protocols`. |
| `protocols.h` | Header-only `ProtocolSettings`: protocol-family enable flags, directory-listing/hidden-file flags, and case-insensitive `allows(scheme)` shared by HTTP, download, and config. | standard library. |
| `bookmarks.{h,cpp}`, `history.{h,cpp}` | In-memory bookmark/history lists backed by line-oriented files under `$XDG_STATE_HOME/bare/` or `~/.local/state/bare/`; history deduplicates, prepends, enforces its limit, and can disable recording. Mutations return status, roll back on save failure, and expose `lastError()`. | `file_io`. |
| `tui.{h,cpp}` | `Tui` lifecycle: locale setup, ncurses initialization/signal restore, `endwin` on destruction, theme palette application (`default`, `mono`, `green`, `amber`, `ocean`, `nord`, `gruvbox`, `solarized`, `dracula`, `rose-pine`, `tokyo`, `catppuccin`, `matrix`) with 256/8-color fallback and per-element color overrides, start-logo visibility, transient notices. | ncursesw, `Config` theme validation. |
| `tui_start.cpp` | Start screen with logo, editable URL field, and initial homepage value. | ncursesw, `tui_text`. |
| `tui_show.cpp` | Main page interaction loop: viewport scrolling, selection of links/controls, form editing including a multiple-select dialog, bookmarks/history/settings/download prompts, live theme/layout refresh, save-failure notices, and production of a `TuiAction` for `main`. | ncursesw, layout/render/input/dialog modules, `forms`, `download` filename helper. |
| `tui_layout.{h,cpp}`, `tui_render.cpp` | Convert `Document` text and controls into wrapped visual lines with link/control IDs using configured tab/page width, then render the visible viewport centered if narrower and status bar with configured links/status hints and colors/attributes. | ncursesw, `tui_text`. |
| `tui_text.{h,cpp}` | UTF-8 decode/encode, display-column width, width-aware fitting/truncation/tail clipping, control-character display sanitizing. | C++/C wide-character APIs (`wcwidth`). |
| `tui_input.cpp`, `tui_dialogs.cpp`, `tui_settings.cpp` | Inline text/password prompt, scrollable bookmark/history list with deletion error reporting, multiple-select dialog, and tabbed scrollable settings editor (General, Network, Tor, Protocols, History, Display; `PgUp`/`PgDn` or `Ctrl-B`/`Ctrl-F`) for text/integer/choice/toggle/multiline fields, with conditional Tor sub-settings, bounded validation, bridge normalization, and atomic config save. | ncursesw, `tui_text`, `Config`, `tor` bridge helpers, callbacks passed by `tui_show`. |

## Protocol and security boundaries

- **Protocol enablement** is enforced before transport dispatch in both
  `HttpClient` and `download_url`: disabled non-HTTP(S) families fail with
  `protocol disabled: <scheme>`. `setProtocolSettings` also drives the native
  listing options, while `download_url` rejects disabled schemes before creating
  a temporary `.part` file. Config defaults keep every released family enabled.
- **libcurl protocols** (`http`, `https`, `ftp`, `ftps`, `gopher`, `gophers`,
  `sftp`, `scp`) are restricted with `CURLOPT_PROTOCOLS_STR` (or the legacy
  bitmask fallback) built from the enabled protocol families. Redirects remain
  restricted to `http,https` with `CURLOPT_REDIR_PROTOCOLS_STR`.
  `CURLOPT_OPENSOCKETFUNCTION` validates the destination address before libcurl
  creates every socket, including redirects and FTP data connections.
- **Tor, `.onion`, and `tor://`**: `.onion` and `tor://` page loads/downloads
  require `tor_enabled`; `tor://` is rewritten to `http://` and both forms are
  accepted only for HTTP(S), otherwise the request fails with an explicit error
  before transport/temp-file work. When Tor is enabled, every HTTP(S) request
  uses `CURLOPT_PROXY=socks5h://host:port` (remote DNS) with `CURLOPT_NOPROXY`
  cleared, while redirect protocols remain restricted to `http,https`. The
  open-socket guard still blocks non-public destinations by default; loopback
  is allowed only when `guard->allow_loopback` is set for an active Tor proxy
  connection, so a remote Tor proxy on a private LAN requires the normal
  private-address opt-in. `TorManager` permits spawning local `tor` only for
  local listener hosts, rejects wildcard hosts (`0.0.0.0`/`::`) in config/UI
  and generation so the SOCKS listener is not exposed, and reuses an existing
  SOCKS5 listener without taking ownership or killing it (the port is checked
  with a SOCKS5 no-authentication greeting; a non-SOCKS service is rejected
  explicitly). After spawning, it waits
  for the SOCKS listener and a new `Bootstrapped 100%` log line (60 s limit,
  resetting the offset if the log is truncated) before returning; readiness
  failures report the Tor log tail. Generated `torrc` uses
  `ClientOnly 1`, `SocksPort`, `DataDirectory`, `Log`, and either
  `UseBridges 0` (bridge mode `off`) or `ClientTransportPlugin obfs4 exec` +
  validated `Bridge obfs4` lines (mode `auto`/`manual`); mode `off` never looks
  up or requires `obfs4proxy`. Bridge lines require a `host:port` address, numeric port
  1–65535, 40-hex fingerprint, and non-empty `cert=`; control characters are
  rejected. Auto-bridge Moat requests are fixed HTTPS-only endpoints with
  redirect restriction to HTTPS, timeouts, and a 1 MiB body cap; responses may
  provide raw bridge strings or bridge objects, parsed lines are validated and
  cached atomically in `$XDG_CONFIG_HOME/bare/tor/auto-bridges`, and discovery
  failures fall back to configured manual bridges when present. The child
  is spawned with `fork`/`execl` (no shell) and stopped on disable, config
  change, or `TorManager` destruction. On Linux the child also sets
  `PR_SET_PDEATHSIG` to `SIGTERM` so an unexpected parent exit does not leave an
  orphan `tor` behind. Readiness waits for both the SOCKS listener and a fresh
  `Bootstrapped 100%` log line, so normal managed startup does not issue the
  first request before Tor can build circuits.
- **Charset handling**: `document_from_response` decodes non-UTF-8 response
  bodies through `decode_response_body`. Detection order is the charset in the
  `Content-Type`, a BOM, an HTML/XML meta charset, UTF-8 validation, then
  `uchardet`. Binary bodies containing NUL bytes are left untouched.
- **Directory display controls** apply across response formatting and native
  clients: `directory_listing=0` prevents FTP listing-to-HTML conversion (raw
  listing bytes render as plain text) and disables `file://`/SMB directory
  listings; `show_hidden_files=0` filters dot-prefixed entries while iterating
  local and SMB directories. Downloads always disable directory listings.
- **Native protocols** (`gemini`, `spartan`, `finger`) use a shared non-blocking
  connect helper that resolves with `getaddrinfo`, checks each candidate with
  `is_public_sockaddr`, and only connects to allowed addresses. The same guard
  is enforced on every redirect target. Public-address blocking remains the
  default; `allow_private_addresses=1` is the explicit opt-in for local/LAN
  browsing.
- **Gemini TLS** uses OpenSSL with `SSL_VERIFY_PEER`, the system trust paths,
  hostname or IP verification via `X509_VERIFY_PARAM`, SNI for DNS names, TLS
  1.2 minimum, and no insecure opt-out. Redirect targets must use `gemini://`.
  Input status `10`/`11` returns an input-required result to `main`; the TUI
  prompt masks `11`, submits the answer as a percent-encoded query, and removes
  the query from the retained URL after a sensitive prompt.
- **Spartan** uses a plain TCP request line with a data block for the decoded
  query and allows redirects only to the same scheme, host, and effective port.
  **Finger** sends a CR/LF-safe username line.
- **Gopher and FTP** payloads are rendered heuristically as menus/listings or
  plain text; binary Gopher item types and binary MIME types become download
  placeholders instead of being sent to the terminal.
- **`file://`** accepts only `file:///...` or `file://localhost/...`, rejects
  userinfo and ports, and opens only regular files or directory listings.
  Symlink/device handling follows `std::filesystem::status`; non-regular entries
  are rejected.
- **`smb://`** is compiled only when pkg-config finds `smbclient`
  (`BARE_HAVE_SMB=1`). Before libsmbclient runs, the native client resolves all
  host addresses and rejects non-public addresses unless private access is
  enabled. libsmbclient performs its own connection after that preflight, so the
  SMB path has a documented DNS/connection TOCTOU window that is weaker than the
  direct socket guard. Without libsmbclient, the scheme returns an explicit
  unavailable error.
- **Downloads** reuse the same protocol allowlists and public-address guards.
  Native schemes stream into a temp file through `native_fetch` with
  `directory_listing=false`; directories are rejected. All temp files are
  removed on failure and renamed only after successful close.

## Ownership and lifetime rules

- **Lexbor objects**: `parse_document` creates a parser and HTML document per
  call and destroys both before returning. The returned `Document` owns only
  plain `std::string`/`std::vector` values; no DOM pointers escape.
- **Curl handles**: `HttpClient` is non-copyable and exclusively owns its
  `CURL *` from construction until destruction. `curl_global_init` runs in
  `main` before `run` and `curl_global_cleanup` after it returns. Downloads
  create and clean up a temporary `CURL *` inside `download_url`.
- **Curl callbacks**: `WriteContext`, `PrivateNetworkGuard`, and output buffers
  live on the stack/caller for the duration of `curl_easy_perform`; callbacks do
  not retain pointers after the call. The open-socket callback is installed for
  every request (including redirects) and rejects non-public addresses unless
  explicitly enabled by configuration or tests. `download_url` closes its
  `FILE *` before removing or renaming the temporary file.
- **Native transports**: `Transport` owns its socket and, for Gemini, its
  OpenSSL context/SSL object, closing all of them in its destructor.
  `BufferedReader` is stack-local and references the transport only during the
  fetch. `native_fetch` invokes the body sink synchronously while data is read;
  `main` appends into `FetchResult::html` and `download_url` writes to the temp
  file. No native callback outlives the fetch.
- **SMB**: `SmbContextGuard` owns `SMBCCTX *` and frees it on scope exit;
  `SmbCredentials` lives on `fetchSmb`'s stack for the duration of the context.
  File and directory handles are closed on every return path.
- **Temporary files**: state writes use a unique temp file in the destination
  directory and rename it only after a successful write and close. Download
  temp files are removed on any failure and renamed only on success.
- **Tor child process**: `TorManager` owns only the child it spawned (`pid_`);
  `stop()` sends `SIGTERM`, waits up to 3 seconds, then sends `SIGKILL` and
  reaps it. The child calls `setsid()`, sets `PR_SET_PDEATHSIG` on Linux, and redirects
  stdin/stdout/stderr to `/dev/null` and the Tor log before `execl`. An
  externally running Tor/SOCKS
  listener that is merely reused is never signaled. `TorManager` is stack
  owned in `main` and its destructor stops a managed child before exit.
- **TUI**: the `Tui` object owns the ncurses lifecycle (`initscr` -> `endwin`)
  and is constructed once in interactive mode. It receives references to
  `Document`, `Config`, `Bookmarks`, and `History` only for the duration of a
  call; returned `TuiAction` values own copies of strings.
- **Session state**: `main` owns `HttpClient`, `Config`, `Tui`, `Bookmarks`,
  `History`, the current `Document`, URL/fragment state, and the back stack.
  `Tui::show` mutates the current `Document` controls in place; `main` owns the
  resulting reload/submit/download transitions.
- **Extractor state**: `parser_detail::Extractor` is a stack object that
  references the `Document` being built; all offsets and form indices refer to
  that document's containers and are valid while the document remains alive.

## Data flow

1. **Interactive page load**: `main` loads `Config`, applies its networking
   options to `HttpClient`, selects the configured theme, optionally asks
   `Tui::startScreen` for an address, normalizes it with `normalize_input_url`,
   splits off any fragment, and (for HTTP(S)/`tor://` with Tor enabled) calls
   `TorManager::ensureRunning` before `HttpClient::get`/`post`. For native
   Gemini input results, `main` prompts through `tuiPromptInput` (masked for
   `11`) and retries with a percent-encoded query, up to two prompts. The
   returned raw bytes and MIME type go through `document_from_response`,
   producing a `Document` plus `effective_url`; history is updated when recording
   is enabled, and a failed history save produces a TUI notice. `Tui::show` lays
   out and renders the document with configured visual options, then returns one
   `TuiAction`.
2. **Link/form handling**: an `Open` action resolves the link against the
   current URL with `resolve_url` (or uses a directly entered address),
   pushes the previous URL, and reloads. A `Submit` action builds a
   `FormSubmission`; POST sends its body and content type through
   `HttpClient::post`, while GET goes through `build_get_target` (replacing an
   existing query) and `HttpClient::get`. `Back` pops the back stack and
   reloads.
3. **Protocol formatting**: `document_from_response` parses HTML via Lexbor;
   converts gemtext/Spartan text, Gopher menus, FTP/file/SMB directory listings,
   and plain text into escaped HTML for the same extraction pipeline; and emits
   a download placeholder for binary MIME types. Native fetches carry MIME
   metadata where the protocol supplies it; file/SMB/FTP fall back to path
   extension inference.
4. **Downloads**: `tui_show` chooses the current page or selected link and
   prompts for a destination; `main` resolves the target, ensures Tor is
   running for HTTP(S)/`tor://` downloads, builds `DownloadOptions` from
   `Config` including Tor proxy fields, and calls `download_url`, which
   validates the scheme, streams into a temp file (libcurl or `native_fetch`),
   and atomically renames. Success/failure is shown via `Tui::notify`.
5. **Persistence**: `Config::save`, `Bookmarks::save`, and `History::save`
   serialize in-memory state and call `write_file_atomic`; startup
   constructors load existing files and create parent directories as needed.
   Failed bookmark/history saves restore the previous in-memory list and expose
   the error through `lastError()` for TUI notices. Settings edits validate
   input, save to a candidate `Config`, and only commit the in-memory copy on
   success; visual theme, color overrides, logo, and history options are refreshed immediately, and
   network/protocol/listing options are applied on subsequent loads and
   downloads (the current page is not re-rendered).
6. **Pipeline mode**: when stdin or stdout is not a tty, `main` still loads
   `Config` and applies its network options, reads an address, ensures Tor is
   running for HTTP(S)/`tor://` targets when enabled, fetches once with
   `HttpClient`, converts the response with `document_from_response`, runs
   `normalizer`, and writes text to stdout. Gemini input-required responses are
   reported as an error because pipeline mode cannot prompt. Lexbor already
   decodes HTML entities, so pipeline mode does not decode entities a second
   time.

## External dependencies and build boundaries

- **libcurl** provides HTTP(S), FTP(S), SFTP/SCP, Gopher(S), redirects, cookies,
  compression, and protocol restrictions for both page fetches and downloads.
- **OpenSSL** provides TLS transport and certificate/hostname verification for
  native `gemini://`.
- **Lexbor** provides HTML5 parsing and entity decoding; `parse_document` is
  the only main-flow entry to it.
- **ncursesw** provides terminal rendering, input (`get_wch`), wide-character
  output, and color/attribute handling. `Tui::applyTheme` maps 13 built-in
  palettes (or `mono`) to ncurses pairs with 256-color values and 8-color
  fallbacks, then applies validated per-element color overrides and the
  start-logo visibility flag; rendered pages, dialogs, prompts, start screen,
  and settings share the same six semantic pairs.
- **libsmbclient** (optional, detected by pkg-config `smbclient`) provides SMB
  file, directory, and authentication APIs behind `BARE_HAVE_SMB`.
- **Tor and obfs4proxy** are optional runtime executables located through
  `PATH` (not linked at build time): `tor` is spawned for managed Tor sessions
  and `obfs4proxy` is referenced by `ClientTransportPlugin` in the generated
  `torrc` when bridges are configured. Moat bridge discovery uses libcurl.
- CMake links the main executable against curl, OpenSSL, Lexbor, ncursesw,
  ICU, uchardet, and optional smbclient. The optional `bare_regression` target
  (`-DBARE_BUILD_TESTS=ON`) links curl, OpenSSL, Lexbor, ICU, uchardet,
  Threads, and optional smbclient without ncurses; TUI text/layout helpers are
  exercised without initializing a terminal, and Tor routing is tested through
  loopback fake SOCKS5 and plain TCP servers.
