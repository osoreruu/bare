# Architecture

`bare` is a single-process C++20 terminal browser. `main.cpp` owns the session
state and drives a small set of independent modules: networking, HTML
extraction, persistence, and ncursesw UI. The same extraction code is used for
interactive pages and non-interactive pipeline output.

## Major modules

| Module | Responsibility | Main dependencies |
| --- | --- | --- |
| `main.cpp` | Process wiring, config-driven `HttpClient`/download setup for both interactive and pipeline modes, interactive/non-interactive mode selection, navigation loop, back stack, GET target cleanup, action dispatch. | All public module headers, libcurl global init, POSIX tty check. |
| `http.{h,cpp}` | `HttpClient`: one persistent libcurl easy handle for page GET/POST, cookies, redirects, HTTP version selection, HTTP(S)-only protocols, non-2xx HTTP status rejection, SSRF socket guard for public addresses, configurable User-Agent/redirect limit/timeouts, and response size cap (32 MiB default). | libcurl, POSIX sockets for the open-socket callback. |
| `download.{h,cpp}` | `download_url` and `suggested_filename`: streaming file download to a unique `.part.XXXXXX` file, SSRF socket guard, HTTP status checks, configurable timeout/stall/redirect/User-Agent options, protocol checks, safe filename generation, atomic rename. | libcurl, POSIX `mkstemp`/`fdopen`/sockets, `http` protocol/version/guard helpers. |
| `parser.{h,cpp}`, `parser_internal.h`, `parser_helpers.*`, `parser_controls.cpp` | Parse raw HTML with Lexbor into a `Document`: readable text, byte-offset links/anchors, forms and form controls. Pre-scans forms and IDs for external `form="id"` association, records multiple-select state, caps DOM traversal at 256 levels, and removes control characters from extracted text/attributes. | Lexbor HTML/dom APIs. |
| `forms.{h,cpp}` | Build form submissions (`FormSubmission` body plus content type) from `Document` controls: URL-encoded, `multipart/form-data`, and `text/plain`; respects disabled controls, radio/checkbox state, single/multiple selects, activated submit buttons, and external form association. | `parser` data types. |
| `url.{h,cpp}` | Normalize user-entered addresses, resolve relative links (paths, queries, fragments, dot segments), split URL fragments. | C++ standard library only. |
| `normalizer.{h,cpp}` | Clean pipeline text: remove CR/tab and collapse more than two consecutive newlines. | C++ standard library. |
| `entities.{h,cpp}` | Auxiliary HTML-entity decoding helper. Current browser flow relies on Lexbor's built-in HTML5 entity parsing; this helper is not on the main page path. | Lexbor. |
| `file_io.{h,cpp}` | `write_file_atomic`: create parent directories, write content to a unique temporary file in the target directory, close it, and rename over the destination; removes temporary files on failure. | POSIX file APIs, `std::filesystem`. |
| `config.{h,cpp}` | `Config`: load/save and validate settings (`homepage`, `download_dir`, `user_agent`, `history_limit`, `save_history`, `http_version`, `connect_timeout`, `transfer_timeout`, `max_response_mb`, `max_redirects`, `allow_private_addresses`, `theme`, `underline_links`, `status_hints`, `tab_width`, `page_width`) under `$XDG_CONFIG_HOME/bare/config` or `~/.config/bare/config`; writes defaults on first run. | `file_io`. |
| `bookmarks.{h,cpp}`, `history.{h,cpp}` | In-memory bookmark/history lists backed by line-oriented files under `$XDG_STATE_HOME/bare/` or `~/.local/state/bare/`; history deduplicates, prepends, enforces its limit, and can disable recording. Mutations return status, roll back on save failure, and expose `lastError()`. | `file_io`. |
| `tui.{h,cpp}` | `Tui` lifecycle: locale setup, ncurses initialization/signal restore, `endwin` on destruction, theme palette application (`default`, `mono`, `green`, `amber`, `ocean`), transient notices. | ncursesw, `Config` theme validation. |
| `tui_start.cpp` | Start screen with logo, editable URL field, and initial homepage value. | ncursesw, `tui_text`. |
| `tui_show.cpp` | Main page interaction loop: viewport scrolling, selection of links/controls, form editing including a multiple-select dialog, bookmarks/history/settings/download prompts, live theme/layout refresh, save-failure notices, and production of a `TuiAction` for `main`. | ncursesw, layout/render/input/dialog modules, `forms`, `download` filename helper. |
| `tui_layout.{h,cpp}`, `tui_render.cpp` | Convert `Document` text and controls into wrapped visual lines with link/control IDs using configured tab/page width, then render the visible viewport centered if narrower and status bar with configured links/status hints and colors/attributes. | ncursesw, `tui_text`. |
| `tui_text.{h,cpp}` | UTF-8 decode/encode, display-column width, width-aware fitting/truncation/tail clipping, control-character display sanitizing. | C++/C wide-character APIs (`wcwidth`). |
| `tui_input.cpp`, `tui_dialogs.cpp`, `tui_settings.cpp` | Inline text/password prompt, scrollable bookmark/history list with deletion error reporting, multiple-select dialog, and generic scrollable settings editor for text/integer/choice/toggle fields with bounded validation and atomic config save. | ncursesw, `tui_text`, `Config`, callbacks passed by `tui_show`. |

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
- **Temporary files**: state writes use a unique temp file in the destination
  directory and rename it only after a successful write and close. Download
  temp files are removed on any failure and renamed only on success.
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
   `Tui::startScreen` for an address, normalizes it with
   `normalize_input_url`, splits off any fragment, and calls
   `HttpClient::get`/`post`. The response HTML goes to
   `parse_document`, producing a `Document` plus `effective_url`; history is
   updated when recording is enabled, and a failed history save produces a TUI
   notice. `Tui::show` lays out and renders the document with configured visual
   options, then returns one `TuiAction`.
2. **Link/form handling**: an `Open` action resolves the link against the
   current URL with `resolve_url` (or uses a directly entered address),
   pushes the previous URL, and reloads. A `Submit` action builds a
   `FormSubmission`; POST sends its body and content type through
   `HttpClient::post`, while GET goes through `build_get_target` (replacing an
   existing query) and `HttpClient::get`. `Back` pops the back stack and
   reloads.
3. **Downloads**: `tui_show` chooses the current page or selected link and
   prompts for a destination; `main` resolves the target, builds
   `DownloadOptions` from `Config`, and calls `download_url`, which validates
   the scheme, streams into a temp file, and atomically renames. Success/failure
   is shown via `Tui::notify`.
4. **Persistence**: `Config::save`, `Bookmarks::save`, and `History::save`
   serialize in-memory state and call `write_file_atomic`; startup
   constructors load existing files and create parent directories as needed.
   Failed bookmark/history saves restore the previous in-memory list and expose
   the error through `lastError()` for TUI notices. Settings edits validate
   input, save to a candidate `Config`, and only commit the in-memory copy on
   success; visual/theme and history options are refreshed immediately, and
   network options are applied on subsequent loads/downloads.
5. **Pipeline mode**: when stdin or stdout is not a tty, `main` still loads
   `Config` and applies its network options, reads an address, fetches once with
   `HttpClient`, extracts with `parser`, runs `normalizer`, and writes text to
   stdout. Lexbor already decodes HTML entities, so pipeline mode does not
   decode entities a second time.

## External dependencies and build boundaries

- **libcurl** provides HTTP(S), redirects, cookies, compression, and protocol
  restrictions for both page fetches and downloads.
- **Lexbor** provides HTML5 parsing and entity decoding; `parse_document` is
  the only main-flow entry to it.
- **ncursesw** provides terminal rendering, input (`get_wch`), wide-character
  output, and color/attribute handling.
- CMake links the main executable against all three stacks. The optional
  `bare_regression` target (`-DBARE_BUILD_TESTS=ON`) links only curl, Lexbor,
  and the non-ncurses testable modules; TUI text helpers are exercised without
  initializing a terminal.
