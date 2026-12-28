<div align="center">
	<img src="src/logo.svg" alt="bare." width="220">

**A lightweight, Lynx-like terminal web browser written in C++20.**

![License](https://img.shields.io/badge/license-GPL--3.0-blue)
![Language](https://img.shields.io/badge/language-C%2B%2B20-orange)
![Platform](https://img.shields.io/badge/platform-Linux-lightgrey)
![Build](https://img.shields.io/badge/build-CMake-064F8C)
![Dependencies](https://img.shields.io/badge/deps-libcurl%20%7C%20lexbor%20%7C%20ncursesw-green)

</div>

## Overview

`bare` is a keyboard-driven web browser for the terminal. It renders readable
text from real HTML5 pages, supports links, forms, cookies, bookmarks, history,
downloads, and persistent settings, while staying small enough to build from a
handful of C++ source files.

The browser uses **Lexbor** for spec-compliant HTML5 parsing and entity
decoding, **libcurl** for networking, and **ncursesw** for wide-character UTF-8
rendering. It works both as an interactive full-screen TUI and as a plain
pipeline-friendly HTML-to-text converter.

## Features

- **HTML5 parsing** via Lexbor with the complete HTML5 named and numeric entity table
- **Readable text rendering** for headings, paragraphs, lists, tables, `<pre>` blocks, `<img alt>`, and common block elements
- **Link navigation** with external and internal `#fragment` anchors
- **Form support** for GET and POST with `application/x-www-form-urlencoded`, `multipart/form-data`, and `text/plain`; text fields, passwords, textareas, checkboxes, radio buttons, single/multiple selects, buttons, hidden and disabled controls, and external `form="id"` association
- **Session cookies** handled by a persistent libcurl handle
- **HTTP protocol selection** in settings: auto, HTTP/0.9, 1.0, 1.1, 2 (TCP), and 3 (UDP/QUIC)
- **UTF-8 and wide-character TUI** with display-width-aware wrapping and terminal resize handling
- **Start screen** with logo, URL input, and pre-filled homepage
- **Persistent bookmarks and history** stored under the XDG directories, with rollback and error notices on save failure
- **History toggle** in settings to stop recording visited pages (incognito-like); existing history is left on disk
- **In-app settings editor** (`o`) for homepage, download directory, history limit, history recording, and HTTP version
- **File downloads** (`d`/`D`) with streaming `.part` files and atomic rename
- **Atomic state writes** for config, bookmarks, and history via temporary files
- **Non-interactive pipeline mode** for scripted HTML-to-text extraction
- **Modular codebase** split into parser, URL, HTTP, forms, TUI, and storage modules

## Hardening and correctness

- Networking accepts only `http` and `https` for requests and redirects; responses are capped at 32 MiB.
- HTTP requests treat any final non-2xx status (for example 404 or 500) as an error, including after redirects; downloads also report HTTP status failures.
- SSRF protection rejects non-global destination addresses (loopback, private, link-local/metadata, CGNAT, multicast, IPv4-mapped, and similar IPv6 ranges) before a socket is opened, for page loads, redirects, and downloads. Local/private addresses are blocked by default.
- Page fetches time out after 30 s total (10 s to connect); downloads allow large files but abort after 30 s below 1 byte/sec.
- Control and ANSI escape bytes are stripped from page text, attributes, form labels, and `textarea`.
- Parsing recurses only 256 DOM levels deep; `parseSize` rejects malformed values and guards overflow.
- URL resolution follows RFC dot-segment removal, preserves trailing slashes, and replaces form GET queries.
- `button type="button"` does not submit a form; password prompts mask input.
- Downloads use a unique `.part.XXXXXX` temp file, sanitize the suggested name, reject non-HTTP(S) protocols, and rename only after success.
- Config, history, and bookmarks are written atomically via temp files under the XDG directories; failed bookmark/history saves roll back in-memory changes and surface an error notice.
- TUI renders UTF-8 by display columns and clips long lines without splitting characters.

## Project Stats

| Metric | Value |
| --- | --- |
| Language | C++20 |
| Source files | 23 `.cpp` modules + 19 `.h` headers (plus `tests/regression.cpp`) |
| Code size | ~3,800 lines of source |
| Parser | Lexbor HTML5 |
| Networking | libcurl with HTTP/2 and HTTP/3 support |
| Terminal UI | ncursesw with UTF-8 rendering |
| Platform | Linux |
| License | GNU GPL v3.0 |

## Requirements

- Linux
- CMake 3.20 or newer
- A C++20 compiler (GCC 10+ or Clang 12+)
- `pkg-config`
- `libcurl` development files
- `lexbor` development files
- `ncursesw` development files

On Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake pkgconf curl lexbor ncurses
```

On Debian/Ubuntu:

```sh
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev liblexbor-dev libncurses-dev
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

The regression test suite spins up local loopback servers to verify HTTP status handling, SSRF blocking, timeouts, response-size limits, POST headers/bodies, download cleanup, plus parser/form/URL/persistence coverage.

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

This mode runs the HTML parser and normalizer and exits without starting ncurses.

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

Open the settings screen with `o`:

- **Homepage** — pre-filled URL on the start screen
- **Download dir** — default directory for downloads
- **History limit** — maximum number of saved history entries
- **HTTP version** — `auto`, `0.9`, `1.0`, `1.1`, `2`, or `3`
- **Save history** — checkbox to enable/disable history recording (`save_history=1`/`0`); turn off for incognito-like browsing without adding new entries

When saving settings changes history options and the history file cannot be written, the config is still saved and the page shows a notice that history was not saved.

Settings are stored at:

- `$XDG_CONFIG_HOME/bare/config`
- or `~/.config/bare/config`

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
├── http.cpp              libcurl transport and HTTP version selection
├── forms.cpp             form encoding and submission bodies
├── file_io.cpp           atomic temp-file writer for state files
├── url.cpp               URL normalization and resolution
├── download.cpp          streaming downloads and atomic file writes
├── config.cpp            persisted configuration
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
