<div align="center">
	<img src="src/logo.svg" alt="bare." width="220">

**A lightweight, terminal web browser written in C++20.**

![License](https://img.shields.io/badge/license-GPL--3.0-blue)
![Language](https://img.shields.io/badge/language-C%2B%2B20-orange)
![Platform](https://img.shields.io/badge/platform-Linux-lightgrey)
![Build](https://img.shields.io/badge/build-CMake-064F8C)
![Dependencies](https://img.shields.io/badge/deps-libcurl%20%7C%20OpenSSL%20%7C%20lexbor%20%7C%20ncursesw-green)

</div>

## Overview

`bare` is a keyboard-driven web browser for the terminal. It renders readable
text from real HTML5 pages, supports links, forms, cookies, bookmarks, history,
downloads, persistent settings, and optional Tor/obfs4 routing for `.onion` and
`tor://` addresses, while staying small enough to build from a handful of C++
source files.

The browser uses **Lexbor** for spec-compliant HTML5 parsing and entity
decoding, **libcurl** for HTTP(S)/FTP(S)/SFTP/SCP/Gopher(S), **OpenSSL** for
native Gemini TLS, and **ncursesw** for wide-character UTF-8 rendering. Optional
**libsmbclient** support enables SMB/CIFS browsing; optional Tor routing uses the
system `tor` and `obfs4proxy` tools. It works both as an interactive full-screen
TUI and as a plain pipeline-friendly text browser and extractor.

## Features

- **HTML5 parsing** via Lexbor with the complete HTML5 named and numeric entity table
- **Readable text rendering** for headings, paragraphs, lists, tables, `<pre>` blocks, `<img alt>`, and common block elements
- **Link navigation** with external and internal `#fragment` anchors
- **Form support** for GET and POST with `application/x-www-form-urlencoded`, `multipart/form-data`, and `text/plain`; text fields, passwords, textareas, checkboxes, radio buttons, single/multiple selects, buttons, hidden and disabled controls, and external `form="id"` association
- **Multi-protocol browsing**: `http://`, `https://`, `ftp://`, `ftps://`,
  `sftp://`, `scp://`, `gopher://`, `gophers://`, `gemini://`, `spartan://`,
  `finger://`, `file://` (local files and directories), optional `smb://`, and
  `tor://` / `.onion` through Tor
- **Tor and obfs4 support**: `.onion` and `tor://` URLs require Tor; when Tor is
  enabled all HTTP(S) loads and downloads are routed through `socks5h://`. `bare`
  can manage a local `tor` process, turn obfs4 bridges off, fetch them
  automatically from Tor Project Moat (cached locally), or accept a multi-line
  list of manual `Bridge obfs4 ...` lines using `obfs4proxy`
- **Protocol-aware rendering**: HTML through Lexbor, gemtext and Spartan text
  with clickable links, Gopher menus, FTP/file/SMB directory listings, plain
  text, and binary-content placeholders
- **Gemini prompts**: `10` input and masked `11` sensitive-input prompts become
  URL-encoded query submissions in the TUI; pipeline mode reports that input is
  required
- **Session cookies** handled by a persistent libcurl handle
- **HTTP protocol selection** in settings: auto, HTTP/0.9, 1.0, 1.1, 2 (TCP), and 3 (UDP/QUIC)
- **Visual customization** in settings: 13 built-in themes (`default`, `mono`, `green`, `amber`, `ocean`, `nord`, `gruvbox`, `solarized`, `dracula`, `rose-pine`, `tokyo`, `catppuccin`, `matrix`), per-element color overrides for links, fragments, controls, accents, selection, and status bar, start-screen logo toggle, link underlines, status-bar hints, tab width, and centered page width
- **Network customization** in settings: connect/transfer timeouts, redirect limit, response-size cap, custom User-Agent, and opt-in private-network access
- **Protocol controls** in settings: independently enable/disable FTP(S), SFTP/SCP, Gopher(S), Gemini, Spartan, Finger, `file://`, and SMB; toggle directory listings and hidden files in local/SMB listings
- **UTF-8 and wide-character TUI** with display-width-aware wrapping and terminal resize handling
- **Charset decoding** for response bodies: explicit charset in `Content-Type`, HTML/XML meta tags, BOM detection, UTF-8 passthrough, and detection via `uchardet`; non-UTF-8 bodies are converted to UTF-8 for rendering
- **Start screen** with logo, URL input, and pre-filled homepage
- **Persistent bookmarks and history** stored under the XDG directories, with rollback and error notices on save failure
- **History toggle** in settings to stop recording visited pages (incognito-like); existing history is left on disk
- **Tabbed in-app settings editor** (`o`) with General, Network, Tor, Protocols, History, and Display tabs, conditional Tor sub-settings, a multi-line manual bridge editor, validation, and atomic save
- **File downloads** (`d`/`D`) for HTML, libcurl-backed, native, and `file://`
  resources with streaming `.part` files and atomic rename
- **Atomic state writes** for config, bookmarks, and history via temporary files
- **Non-interactive pipeline mode** for scripted HTML-to-text extraction
- **Modular codebase** split into parser, URL, HTTP, forms, TUI, and storage modules

## Hardening and correctness

- libcurl-backed requests allow only `http`, `https`, `ftp`, `ftps`, `gopher`, `gophers`, `sftp`, and `scp`; libcurl redirects remain restricted to `http` and `https`. Responses are capped at 32 MiB by default (`max_response_mb`).
- Native `gemini://` requires TLS certificate and hostname/IP verification (TLS 1.2+, system trust store, SNI); certificate failures are errors with no opt-out. Gemini redirects must stay on `gemini://`; Spartan redirects must stay on the same scheme, host, and effective port.
- HTTP requests treat any final non-2xx status (for example 404 or 500) as an error, including after redirects; downloads also report HTTP status failures.
- SSRF protection rejects non-global destination addresses (loopback, private, link-local/metadata, CGNAT, multicast, IPv4-mapped, and similar IPv6 ranges) before a socket is opened, for page loads, redirects, and downloads across libcurl and native protocols. Local/private addresses are blocked by default; `allow_private_addresses=1` is an explicit opt-in for local network browsing. SMB pre-resolves all host addresses and checks them before libsmbclient connects (see limitations in `ARCHITECTURE.md`).
- Each non-HTTP(S) protocol family can be disabled in settings; disabled schemes fail with `protocol disabled: <scheme>` for page loads and downloads before any network or filesystem access. Disabling a family also removes its libcurl schemes from the transport allowlist.
- **Tor routing**: `.onion` and `tor://` URLs require Tor to be enabled and support only HTTP(S); `tor://` is rewritten to `http://` for transport. When Tor is enabled, all HTTP(S) page loads and downloads use `socks5h://tor_proxy_host:tor_proxy_port` with remote DNS. The SSRF socket guard still blocks non-public destinations by default; loopback is permitted only for the configured Tor SOCKS proxy connection while Tor routing is active. Managed `tor` starts only for local listener hosts (wildcard `0.0.0.0`/`::` hosts are rejected), writes `ClientOnly 1` plus obfs4 transport/bridge lines to `torrc`, and stops its child process on disable or exit; an already listening SOCKS5 proxy is reused and left running (an open non-SOCKS5 port is rejected with an explicit error). Auto bridge discovery uses fixed HTTPS-only endpoints with redirect restrictions, redirect/timeout limits, and a 1 MiB response cap, extracts both raw bridge lines and bridge objects, and falls back to configured manual bridges if discovery fails. Manual bridges are validated (`Bridge obfs4 <host:port> <40-hex fingerprint> cert=...`, with optional `Bridge ` prefix). Missing `tor`/`obfs4proxy` errors include an install hint based on `/etc/os-release`.
- `file://` accepts only local hosts (`file:///path` or `file://localhost/path`), rejects userinfo and ports, and reads only regular files or directory listings. Directory URLs cannot be downloaded as files. `directory_listing=0` rejects `file://`/SMB directories and leaves FTP listings as plain text; `show_hidden_files=0` hides dot-prefixed entries in `file://` and SMB listings.
- Native downloads use an idle transfer timeout while curl downloads keep the low-speed timeout; both finish through a unique temporary file and atomic rename. `smb://` requires a build with `BARE_HAVE_SMB`/libsmbclient and otherwise reports that SMB support is unavailable.
- Page fetches default to a 30 s total timeout and 10 s connect timeout; downloads allow large files but default to aborting after 30 s below 1 byte/sec. Both are configurable with `connect_timeout` and `transfer_timeout`.
- Control and ANSI escape bytes are stripped from page text, attributes, form labels, and `textarea`.
- Parsing recurses only 256 DOM levels deep; `parseSize` rejects malformed values and guards overflow.
- URL resolution follows RFC dot-segment removal, preserves trailing slashes, and replaces form GET queries.
- `button type="button"` does not submit a form; password prompts mask input.
- Downloads use a unique `.part.XXXXXX` temp file, sanitize the suggested name, allow only the supported protocol set, and rename only after success.
- Config, history, and bookmarks are written atomically via temp files under the XDG directories; failed bookmark/history saves roll back in-memory changes and surface an error notice.
- TUI renders UTF-8 by display columns and clips long lines without splitting characters.
- Response bodies that are not valid UTF-8 are decoded using the charset declared in `Content-Type`, `<meta charset>`, an XML encoding declaration, a BOM, or `uchardet`; binary responses with NUL bytes are left untouched.

## Project Stats

| Metric | Value |
| --- | --- |
| Language | C++20 |
| Source files | 27 `.cpp` modules + 24 `.h` headers (plus `tests/regression.cpp`) |
| Code size | ~10,200 lines of source (excluding tests) |
| Parser | Lexbor HTML5 |
| Networking | libcurl (HTTP/2, HTTP/3, FTP(S), SFTP/SCP, Gopher(S), SOCKS5h), OpenSSL, optional libsmbclient; ICU (ucnv) and uchardet for charset conversion/detection |
| Tor runtime (optional) | `tor` + `obfs4proxy` for managed Tor/obfs4 routing; auto bridges via Tor Project Moat |
| Terminal UI | ncursesw with UTF-8 rendering |
| Platform | Linux |
| License | GNU GPL v3.0 |

## Requirements

- Linux
- CMake 3.20 or newer
- A C++20 compiler (GCC 10+ or Clang 12+)
- `pkg-config`
- `libcurl` development files
- OpenSSL development files (`libssl` and `libcrypto`; required for Gemini TLS)
- `lexbor` development files
- `ncursesw` development files
- `libicu` (uc) development files for charset conversion
- `uchardet` development files for encoding detection
- Optional: Samba `libsmbclient` development files for `smb://` support
- Optional runtime tools: `tor` and `obfs4proxy` for built-in Tor/obfs4 support (not required to build)

On Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake pkgconf curl openssl lexbor ncurses icu-uc uchardet
# Optional SMB support:
sudo pacman -S --needed smbclient
# Optional Tor/obfs4 support at runtime:
sudo pacman -S --needed tor obfs4proxy
```

On Debian/Ubuntu:

```sh
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev libssl-dev liblexbor-dev libncurses-dev libicu-dev uchardet
# Optional SMB support:
sudo apt install libsmbclient-dev
# Optional Tor/obfs4 support at runtime:
sudo apt install tor obfs4proxy
```

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The resulting binary is `build/bare`.

To build and run the regression tests:

```sh
cmake -S . -B build -DBARE_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The regression test suite spins up local loopback servers to verify HTTP status handling, SSRF blocking, timeouts, response-size limits, redirect limits, custom User-Agent propagation, POST headers/bodies, download cleanup, config parsing/saving, layout tabbing/wrapping, plus parser/form/URL/persistence coverage. Protocol fixtures cover TLS-verified Gemini (redirects, input prompts, certificate rejection, binary and slow-download handling), Spartan, Finger, Gopher, FTP, local `file://` files/directories, native download cleanup, and `smb://` preflight/optional-build behavior. Tor fixtures use local fake SOCKS5 and plain TCP servers to verify `.onion` and `tor://` page/download routing, disabled-Tor errors, bridge-line normalization, Moat JSON bridge parsing, `torrc` generation, SOCKS5 listener reuse and non-SOCKS port rejection, and missing-binary install hints without needing Tor network access; visual settings parsing/persistence is covered by regression tests and PTY checks. Live Tor bootstrap/obfs4 connectivity still requires network access to the Tor network.

For a local test build without installing:

```sh
./build/bare https://example.com
```

## Usage

### Interactive TUI

```sh
./build/bare
```

Starts the title screen. Enter a URL or use the configured homepage.

```sh
./build/bare https://example.com
```

Opens the given URL directly in the terminal UI.

### Plain pipeline mode

When stdin or stdout is not a TTY, `bare` prints normalized plain text:

```sh
./build/bare https://example.com > page.txt
```

This mode runs the response formatter (`document_from_response`) and normalizer
and exits without starting ncurses. Supported schemes work in pipeline mode too;
Gemini prompts report `input required` because no interactive answer is
available.

### Supported protocols

| Scheme | Transport | Notes |
| --- | --- | --- |
| `http`, `https` | libcurl | Redirects limited to HTTP(S); cookies and forms supported; routed through Tor SOCKS5h when Tor is enabled |
| `.onion` | Tor SOCKS5h | Use in `http://`/`https://` URLs; requires Tor enabled |
| `tor` | Tor SOCKS5h | `tor://host/path` alias for `http://host/path` through Tor; requires Tor enabled |
| `ftp`, `ftps` | libcurl | Files and directory listings; redirects limited to HTTP(S) |
| `sftp`, `scp` | libcurl/libssh2 | Remote files; use `user@host` in the URL and SSH keys/agent |
| `gopher`, `gophers` | libcurl | Menus, text, and binary placeholders |
| `gemini` | Native OpenSSL | TLS verification required; `10`/`11` input prompts in the TUI |
| `spartan`, `finger` | Native TCP | Gemtext/text rendering; Spartan same-host redirects |
| `file` | Native local I/O | Local regular files and directory listings only |
| `smb` | Optional libsmbclient | `smb://[domain;]user:password@host/share/path`; requires a build with SMB support |

Settings for private-network access, timeouts, redirect limits, User-Agent,
response-size limits, protocol enablement, Tor/obfs4, and directory/hidden-file
display apply across the applicable protocols. `file://` never opens a network
socket.

## Keybindings

| Key | Action |
| --- | --- |
| `Up` / `Down` / `j` / `k` | Scroll page |
| `Tab` / `Left` / `Right` | Move between links and form controls |
| `Enter` | Follow link, edit field, toggle control, submit form |
| `g` | Open URL prompt |
| `o` | Open settings editor |
| `m` | Save current page as bookmark |
| `b` | Open bookmarks list |
| `h` | Open history list |
| `d` / `D` | Download current page / download link |
| `Backspace` | Go back |
| `q` | Quit |

## Settings

Open the tabbed settings screen with `o`. Switch tabs with `PgUp`/`PgDn` (or `Ctrl-B`/`Ctrl-F`), move between fields with `Tab`/arrows, change choices/toggles with `Left`/`Right` or `Space`, press `Enter` to save (or `Ctrl-S` inside the manual bridge field), and press `Esc` to cancel. The tabs are General, Network, Tor, Protocols, History, and Display.

**General**

- **Homepage** — pre-filled URL on the start screen
- **Download dir** — default directory for downloads
- **User agent** — custom `User-Agent` header sent for page loads and downloads

**Network**

- **HTTP version** — `auto`, `0.9`, `1.0`, `1.1`, `2`, or `3`
- **Connect timeout (s)** — TCP connect timeout, 1–3600 seconds (default 10)
- **Transfer timeout (s)** — page transfer total timeout and download low-speed timeout, 1–86400 seconds (default 30)
- **Max redirects** — 0–100 redirect hops (default 5; `0` disables redirect following)
- **Max response (MiB)** — maximum page response body, 1–4096 MiB (default 32)
- **Allow private network** — opt-in bypass of the SSRF address guard for loopback/LAN browsing (default off)

**Tor**

Tor sub-settings are hidden while `Enable Tor` is off. In the Tor tab, toggling `Enable Tor` reveals the remaining fields immediately.

- **Enable Tor** — route HTTP(S) traffic and allow `.onion`/`tor://` URLs through the Tor SOCKS proxy (`tor_enabled`, default off)
- **Tor proxy host** — SOCKS proxy host (`tor_proxy_host`, default `127.0.0.1`; wildcard `0.0.0.0`/`::` is rejected)
- **Tor proxy port** — SOCKS proxy port, 1–65535 (`tor_proxy_port`, default `9050`)
- **obfs4 bridges** — `off (direct Tor)` connects directly without bridges and does not require `obfs4proxy`; `auto (fetch obfs4)` fetches bridges from Tor Project Moat (`https://bridges.torproject.org/moat/circumvention/request`) and caches them in `$XDG_CONFIG_HOME/bare/tor/auto-bridges`; `manual (custom obfs4)` uses the lines entered below (`tor_bridge_mode`, default `auto`)
- **Manual bridges** — visible only in `manual` mode; multi-line field for one or more `obfs4 <host:port> <40-hex fingerprint> cert=...` lines (the `Bridge ` prefix is optional; blank/`#` lines are ignored). Values are normalized and validated on save (`tor_manual_bridges`). Press `Enter` for a new line, `Ctrl-S` to save, and `Ctrl-U` to clear.

When `Enable Tor` is on and the configured proxy host is local, `bare` starts `tor -f $XDG_CONFIG_HOME/bare/tor/torrc` on demand (using `obfs4proxy` only in `auto`/`manual` bridge modes; `off` generates `UseBridges 0`), reuses an already listening SOCKS port, restarts when Tor settings change, and stops the managed process when Tor is disabled or the browser exits. The generated `torrc`, Tor data directory, log, and auto-bridge cache live under `$XDG_CONFIG_HOME/bare/tor/`. Missing `tor` or `obfs4proxy` binaries produce an install hint based on `/etc/os-release`. If auto bridge discovery fails (for example while offline) and manual bridges are configured, `bare` falls back to those manual bridges; otherwise configure manual bridges or place cached bridge lines in `$XDG_CONFIG_HOME/bare/tor/auto-bridges`. Managed startup waits for both the SOCKS listener and `Bootstrapped 100%` in the Tor log (up to 60 seconds, with the log tail on failure), so the first page load does not race bootstrapping. The managed Tor child is also stopped by the kernel if `bare` exits unexpectedly.

**Protocols**

- **Enable FTP(S)** — allow `ftp://` and `ftps://` page loads/downloads (`enable_ftp`, default on)
- **Enable SFTP/SCP** — allow `sftp://` and `scp://` page loads/downloads (`enable_sftp`, default on)
- **Enable Gopher(S)** — allow `gopher://` and `gophers://` page loads/downloads (`enable_gopher`, default on)
- **Enable Gemini** — allow native `gemini://` page loads/downloads (`enable_gemini`, default on)
- **Enable Spartan** — allow native `spartan://` page loads/downloads (`enable_spartan`, default on)
- **Enable Finger** — allow native `finger://` page loads/downloads (`enable_finger`, default on)
- **Enable local file** — allow local `file://` browsing and downloads (`enable_file`, default on)
- **Enable SMB** — allow `smb://` page loads/downloads when built with libsmbclient (`enable_smb`, default on)
- **Directory listings** — show FTP/file/SMB directory listings (`directory_listing`, default on); when off, `file://`/SMB directories report `path is a directory` and FTP listings render as plain text
- **Show hidden files** — include dot-prefixed entries in `file://` and SMB directory listings (`show_hidden_files`, default on)

**History**

- **Save history** — enable/disable history recording (`save_history=1`/`0`); turn off for incognito-like browsing without adding new entries
- **History limit** — maximum number of saved history entries (default 500)

**Display**

- **Theme** — `default`, `mono` (no colors), `green`, `amber`, `ocean`, `nord`, `gruvbox`, `solarized`, `dracula`, `rose-pine`, `tokyo`, `catppuccin`, or `matrix` (`theme`). Themes use 256-color palettes when available and fall back to the 8-color palette; `mono` disables colors
- **Link color** — override normal link color (`link_color`)
- **Fragment color** — override `#fragment` link color (`fragment_color`)
- **Control color** — override form-control text color (`control_color`)
- **Accent color** — override the start-screen logo and settings/dialog accent text such as panel titles, tabs, labels, and hints (`accent_color`)
- **Selection fg / Selection bg** — override selected item and active-field foreground/background (`selection_fg`, `selection_bg`)
- **Status fg / Status bg** — override status bar, headers, footers, and prompt colors (`status_fg`, `status_bg`)
- Color overrides accept `(theme)` (empty = use theme palette), `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, or any `bright_*` variant; on 8-color terminals bright colors map to the base palette
- **Underline links** — toggle link underlines (`underline_links`)
- **Status hints** — toggle the keybinding hint text in the status bar (`status_hints`)
- **Start logo** — show or hide the ASCII logo on the start screen (`show_logo`)
- **Tab width** — tab display width, 1–16 spaces (default 4)
- **Page width** — maximum content width in columns, 0–1000, or `0` for full terminal width; narrower pages are centered

Note: `tor_manual_bridges` is stored in the config file with newlines escaped as `\n`; the settings editor presents it as a multi-line field.

Settings and Tor state are stored at:

- `$XDG_CONFIG_HOME/bare/config`
- or `~/.config/bare/config`
- Tor runtime files: `$XDG_CONFIG_HOME/bare/tor/` (`torrc`, `data/`, `tor.log`, `auto-bridges`)

Bookmarks and history are stored at:

- `$XDG_STATE_HOME/bare/`
- or `~/.local/state/bare/`

## Project Structure

```text
src/
├── main.cpp              application flow and navigation loop
├── parser.cpp            HTML extraction and forms discovery
├── parser_controls.cpp   input, textarea, select, and button parsing
├── parser_helpers.cpp    DOM and attribute helpers
├── normalizer.cpp        whitespace and line normalization
├── entities.cpp          HTML entity helper utilities
├── http.cpp              libcurl transport, Tor SOCKS5h routing, protocol allowlist, native dispatch
├── tor.cpp               Tor process manager, torrc/Moat bridge handling, install hints
├── native.cpp            native Gemini/Spartan/Finger/file/SMB clients and SSRF checks
├── content.cpp           response MIME handling and protocol-to-HTML formatting
├── forms.cpp             form encoding and submission bodies
├── file_io.cpp           atomic temp-file writer for state files
├── resource.h           RAII guards for fd, temp-path, stdio, and addrinfo ownership
├── url.cpp               URL normalization, resolution, and percent encoding
├── download.cpp          curl/native streaming downloads and atomic file writes
├── config.cpp            persisted configuration and option parsing
├── history.cpp           persisted navigation history
├── bookmarks.cpp         persisted bookmarks
├── tui.cpp               ncurses lifecycle and colors
├── tui_show.cpp          main page interaction loop
├── tui_render.cpp        page rendering
├── tui_layout.cpp        text layout and wrapping
├── tui_text.cpp          UTF-8 decoding and display width helpers
├── tui_input.cpp         inline text prompt
├── tui_dialogs.cpp       bookmarks, history, and download dialogs
├── tui_start.cpp         start screen
└── tui_settings.cpp      settings editor
```

## License

`bare` is licensed under the GNU General Public License v3.0. See [LICENSE](LICENSE) for details.
