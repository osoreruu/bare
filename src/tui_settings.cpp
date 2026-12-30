#include "tui.h"
#include "config.h"
#include "tor.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct LineRange {
	size_t start = 0;
	size_t end = 0;
};

std::vector<LineRange> splitValueLines(const std::string &value) {
	std::vector<LineRange> lines;
	size_t start = 0;
	for (size_t i = 0; i < value.size(); ++i) {
		if (value[i] == '\n') {
			lines.push_back({start, i});
			start = i + 1;
		}
	}
	lines.push_back({start, value.size()});
	return lines;
}

std::string trimValue(const std::string &value) {
	size_t start = 0;
	while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
		++start;
	}
	size_t end = value.size();
	while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
		--end;
	}
	return value.substr(start, end - start);
}

std::wstring visibleValue(const std::string &value, int width, size_t cursor,
                          bool selected, int &cursor_column) {
	struct CharInfo {
		wchar_t c;
		size_t start;
		int width;
	};
	std::vector<CharInfo> chars;
	for (size_t pos = 0; pos < value.size();) {
		tui_detail::DecodedChar decoded = tui_detail::decodeUtf8(value, pos);
		size_t next = std::min(value.size(), pos + decoded.length);
		wchar_t display = decoded.value;
		if (display == L'\n' || display == L'\r') {
			display = L'\u21B5';
		} else if (display < 0x20 || (display >= 0x7F && display <= 0x9F)) {
			display = L' ';
		}
		chars.push_back({display, pos, tui_detail::charWidth(display)});
		pos = next;
	}

	int cursor_width = 0;
	for (const CharInfo &info : chars) {
		if (info.start < cursor) {
			cursor_width += info.width;
		} else {
			break;
		}
	}

	size_t start_index = 0;
	int skipped = 0;
	if (selected) {
		int max_prefix = std::max(0, width - 1);
		while (start_index < chars.size() && cursor_width - skipped > max_prefix) {
			skipped += chars[start_index].width;
			++start_index;
		}
	}

	std::wstring result;
	int used = 0;
	for (size_t i = start_index; i < chars.size() && used < width; ++i) {
		if (used + chars[i].width > width) {
			break;
		}
		result.push_back(chars[i].c);
		used += chars[i].width;
	}
	while (used < width) {
		result.push_back(L' ');
		++used;
	}
	cursor_column = selected ? std::clamp(cursor_width - skipped, 0, std::max(0, width - 1)) : width;
	return result;
}

void moveCursorLeft(const std::string &value, size_t &cursor) {
	if (cursor == 0) {
		return;
	}
	--cursor;
	while (cursor > 0 &&
	       (static_cast<unsigned char>(value[cursor]) & 0xC0) == 0x80) {
		--cursor;
	}
}

void moveCursorRight(const std::string &value, size_t &cursor) {
	if (cursor >= value.size()) {
		return;
	}
	++cursor;
	while (cursor < value.size() &&
	       (static_cast<unsigned char>(value[cursor]) & 0xC0) == 0x80) {
		++cursor;
	}
}

void erasePreviousChar(std::string &value, size_t &cursor) {
	if (cursor == 0) {
		return;
	}
	size_t previous = cursor - 1;
	while (previous > 0 &&
	       (static_cast<unsigned char>(value[previous]) & 0xC0) == 0x80) {
		--previous;
	}
	value.erase(previous, cursor - previous);
	cursor = previous;
}

void eraseNextChar(std::string &value, size_t cursor) {
	if (cursor >= value.size()) {
		return;
	}
	size_t next = cursor + 1;
	while (next < value.size() &&
	       (static_cast<unsigned char>(value[next]) & 0xC0) == 0x80) {
		++next;
	}
	value.erase(cursor, next - cursor);
}

} // namespace

bool Tui::configScreen(Config &config) {
	enum class FieldKind {
		Text,
		Integer,
		Choice,
		Toggle,
		Multiline
	};

	enum TabId {
		TabGeneral = 0,
		TabNetwork,
		TabTor,
		TabProtocols,
		TabHistory,
		TabDisplay,
		TabCount
	};

	struct Field {
		const char *label = "";
		FieldKind kind = FieldKind::Text;
		int tab = TabGeneral;
		std::string *text = nullptr;
		const std::vector<std::string> *choices = nullptr;
		const std::vector<std::string> *choice_labels = nullptr;
		size_t *choice_index = nullptr;
		bool *toggle = nullptr;
	};

	enum FieldPosition : int {
		FieldHomepage,
		FieldDownloadDir,
		FieldUserAgent,
		FieldHttpVersion,
		FieldConnectTimeout,
		FieldTransferTimeout,
		FieldMaxRedirects,
		FieldMaxResponse,
		FieldAllowPrivate,
		FieldTorEnabled,
		FieldTorProxyHost,
		FieldTorProxyPort,
		FieldTorBridgeMode,
		FieldTorManualBridges,
		FieldEnableFtp,
		FieldEnableSftp,
		FieldEnableGopher,
		FieldEnableGemini,
		FieldEnableSpartan,
		FieldEnableFinger,
		FieldEnableFile,
		FieldEnableSmb,
		FieldDirectoryListing,
		FieldShowHiddenFiles,
		FieldSaveHistory,
		FieldHistoryLimit,
		FieldTheme,
		FieldLinkColor,
		FieldFragmentColor,
		FieldControlColor,
		FieldAccentColor,
		FieldSelectionFg,
		FieldSelectionBg,
		FieldStatusFg,
		FieldStatusBg,
		FieldShowLogo,
		FieldUnderline,
		FieldStatusHints,
		FieldTabWidth,
		FieldPageWidth,
		FieldCount
	};

	static const char *const tabNames[TabCount] = {
		"General", "Network", "Tor", "Protocols", "History", "Display"
	};
	static const std::vector<std::string> versionKeys = {
		"auto", "0.9", "1.0", "1.1", "2", "3"
	};
	static const std::vector<std::string> versionLabels = {
		"auto (TCP/UDP)",
		"HTTP/0.9 (TCP)",
		"HTTP/1.0 (TCP)",
		"HTTP/1.1 (TCP)",
		"HTTP/2 (TCP)",
		"HTTP/3 (UDP/QUIC)"
	};
	static const std::vector<std::string> themeKeys = {
		"default", "mono", "green", "amber", "ocean", "nord", "gruvbox",
		"solarized", "dracula", "rose-pine", "tokyo", "catppuccin", "matrix"
	};
	static const std::vector<std::string> themeLabels = {
		"default", "monochrome", "green", "amber", "ocean", "nord", "gruvbox",
		"solarized", "dracula", "rose-pine", "tokyo", "catppuccin", "matrix"
	};
	static const std::vector<std::string> colorKeys = {
		"", "black", "red", "green", "yellow", "blue", "magenta", "cyan",
		"white", "bright_black", "bright_red", "bright_green", "bright_yellow",
		"bright_blue", "bright_magenta", "bright_cyan", "bright_white"
	};
	static const std::vector<std::string> colorLabels = {
		"(theme)", "black", "red", "green", "yellow", "blue", "magenta", "cyan",
		"white", "bright black", "bright red", "bright green", "bright yellow",
		"bright blue", "bright magenta", "bright cyan", "bright white"
	};
	static const std::vector<std::string> bridgeKeys = {
		"off", "auto", "manual"
	};
	static const std::vector<std::string> bridgeLabels = {
		"off (direct Tor)", "auto (fetch obfs4)", "manual (custom obfs4)"
	};

	std::string homepage = config.homepage;
	std::string download_dir = config.download_dir;
	std::string user_agent = config.user_agent;
	std::string connect_timeout = std::to_string(config.connect_timeout);
	std::string transfer_timeout = std::to_string(config.transfer_timeout);
	std::string max_redirects = std::to_string(config.max_redirects);
	std::string max_response_mb = std::to_string(config.max_response_mb);
	bool allow_private_addresses = config.allow_private_addresses;
	bool tor_enabled = config.tor_enabled;
	std::string tor_proxy_host = config.tor_proxy_host;
	std::string tor_proxy_port = std::to_string(config.tor_proxy_port);
	std::string tor_manual_bridges = config.tor_manual_bridges;
	bool enable_ftp = config.protocols.ftp;
	bool enable_sftp = config.protocols.sftp;
	bool enable_gopher = config.protocols.gopher;
	bool enable_gemini = config.protocols.gemini;
	bool enable_spartan = config.protocols.spartan;
	bool enable_finger = config.protocols.finger;
	bool enable_file = config.protocols.file;
	bool enable_smb = config.protocols.smb;
	bool directory_listing = config.protocols.directory_listing;
	bool show_hidden_files = config.protocols.show_hidden_files;
	bool save_history = config.save_history;
	std::string history_limit = std::to_string(config.history_limit);
	bool show_logo = config.show_logo;
	bool underline_links = config.underline_links;
	bool status_hints = config.status_hints;
	std::string tab_width = std::to_string(config.tab_width);
	std::string page_width = std::to_string(config.page_width);

	auto findChoice = [](const std::vector<std::string> &keys, const std::string &value) {
		for (size_t i = 0; i < keys.size(); ++i) {
			if (keys[i] == value) {
				return i;
			}
		}
		return size_t{0};
	};
	size_t version_index = findChoice(versionKeys, config.http_version);
	size_t theme_index = findChoice(themeKeys, config.theme);
	size_t link_color_index = findChoice(colorKeys, config.link_color);
	size_t fragment_color_index = findChoice(colorKeys, config.fragment_color);
	size_t control_color_index = findChoice(colorKeys, config.control_color);
	size_t accent_color_index = findChoice(colorKeys, config.accent_color);
	size_t selection_fg_index = findChoice(colorKeys, config.selection_fg);
	size_t selection_bg_index = findChoice(colorKeys, config.selection_bg);
	size_t status_fg_index = findChoice(colorKeys, config.status_fg);
	size_t status_bg_index = findChoice(colorKeys, config.status_bg);
	size_t bridge_index = findChoice(bridgeKeys, config.tor_bridge_mode);

	auto textField = [](const char *label, FieldKind kind, int tab, std::string *text) {
		Field field;
		field.label = label;
		field.kind = kind;
		field.tab = tab;
		field.text = text;
		return field;
	};
	auto choiceField = [](const char *label, int tab,
	                      const std::vector<std::string> *choices,
	                      const std::vector<std::string> *labels,
	                      size_t *index) {
		Field field;
		field.label = label;
		field.kind = FieldKind::Choice;
		field.tab = tab;
		field.choices = choices;
		field.choice_labels = labels;
		field.choice_index = index;
		return field;
	};
	auto toggleField = [](const char *label, int tab, bool *toggle) {
		Field field;
		field.label = label;
		field.kind = FieldKind::Toggle;
		field.tab = tab;
		field.toggle = toggle;
		return field;
	};

	std::vector<Field> fields;
	fields.reserve(FieldCount);
	fields.push_back(textField("Homepage", FieldKind::Text, TabGeneral, &homepage));
	fields.push_back(textField("Download dir", FieldKind::Text, TabGeneral, &download_dir));
	fields.push_back(textField("User agent", FieldKind::Text, TabGeneral, &user_agent));
	fields.push_back(choiceField("HTTP version", TabNetwork, &versionKeys, &versionLabels,
	                             &version_index));
	fields.push_back(textField("Connect timeout (s)", FieldKind::Integer, TabNetwork,
	                           &connect_timeout));
	fields.push_back(textField("Transfer timeout (s)", FieldKind::Integer, TabNetwork,
	                           &transfer_timeout));
	fields.push_back(textField("Max redirects (0=off)", FieldKind::Integer, TabNetwork,
	                           &max_redirects));
	fields.push_back(textField("Max response (MiB)", FieldKind::Integer, TabNetwork,
	                           &max_response_mb));
	fields.push_back(toggleField("Allow private network", TabNetwork,
	                             &allow_private_addresses));
	fields.push_back(toggleField("Enable Tor", TabTor, &tor_enabled));
	fields.push_back(textField("Tor proxy host", FieldKind::Text, TabTor, &tor_proxy_host));
	fields.push_back(textField("Tor proxy port", FieldKind::Integer, TabTor, &tor_proxy_port));
	fields.push_back(choiceField("obfs4 bridges", TabTor, &bridgeKeys, &bridgeLabels,
	                             &bridge_index));
	fields.push_back(textField("Manual bridges", FieldKind::Multiline, TabTor,
	                           &tor_manual_bridges));
	fields.push_back(toggleField("Enable FTP(S)", TabProtocols, &enable_ftp));
	fields.push_back(toggleField("Enable SFTP/SCP", TabProtocols, &enable_sftp));
	fields.push_back(toggleField("Enable Gopher(S)", TabProtocols, &enable_gopher));
	fields.push_back(toggleField("Enable Gemini", TabProtocols, &enable_gemini));
	fields.push_back(toggleField("Enable Spartan", TabProtocols, &enable_spartan));
	fields.push_back(toggleField("Enable Finger", TabProtocols, &enable_finger));
	fields.push_back(toggleField("Enable local file", TabProtocols, &enable_file));
	fields.push_back(toggleField("Enable SMB", TabProtocols, &enable_smb));
	fields.push_back(toggleField("Directory listings", TabProtocols, &directory_listing));
	fields.push_back(toggleField("Show hidden files", TabProtocols, &show_hidden_files));
	fields.push_back(toggleField("Save history", TabHistory, &save_history));
	fields.push_back(textField("History limit", FieldKind::Integer, TabHistory,
	                           &history_limit));
	fields.push_back(choiceField("Theme", TabDisplay, &themeKeys, &themeLabels,
	                             &theme_index));
	fields.push_back(choiceField("Link color", TabDisplay, &colorKeys, &colorLabels,
	                             &link_color_index));
	fields.push_back(choiceField("Fragment color", TabDisplay, &colorKeys, &colorLabels,
	                             &fragment_color_index));
	fields.push_back(choiceField("Control color", TabDisplay, &colorKeys, &colorLabels,
	                             &control_color_index));
	fields.push_back(choiceField("Accent color", TabDisplay, &colorKeys, &colorLabels,
	                             &accent_color_index));
	fields.push_back(choiceField("Selection fg", TabDisplay, &colorKeys, &colorLabels,
	                             &selection_fg_index));
	fields.push_back(choiceField("Selection bg", TabDisplay, &colorKeys, &colorLabels,
	                             &selection_bg_index));
	fields.push_back(choiceField("Status fg", TabDisplay, &colorKeys, &colorLabels,
	                             &status_fg_index));
	fields.push_back(choiceField("Status bg", TabDisplay, &colorKeys, &colorLabels,
	                             &status_bg_index));
	fields.push_back(toggleField("Underline links", TabDisplay, &underline_links));
	fields.push_back(toggleField("Status hints", TabDisplay, &status_hints));
	fields.push_back(toggleField("Start logo", TabDisplay, &show_logo));
	fields.push_back(textField("Tab width", FieldKind::Integer, TabDisplay, &tab_width));
	fields.push_back(textField("Page width (0=auto)", FieldKind::Integer, TabDisplay,
	                           &page_width));

	int active_tab = TabGeneral;
	int selected = 0;
	size_t cursor = homepage.size();
	int scroll_offset = 0;
	std::string error;

	auto visibleFields = [&]() {
		std::vector<int> result;
		for (int i = 0; i < static_cast<int>(fields.size()); ++i) {
			const Field &field = fields[static_cast<size_t>(i)];
			if (field.tab != active_tab) {
				continue;
			}
			if (field.tab == TabTor && i != FieldTorEnabled && !tor_enabled) {
				continue;
			}
			if (i == FieldTorManualBridges && bridgeKeys[bridge_index] != "manual") {
				continue;
			}
			result.push_back(i);
		}
		return result;
	};

	auto saveSettings = [&]() -> bool {
		auto fail = [&](int field_index, std::string message) -> bool {
			error = std::move(message);
			if (field_index >= 0 && field_index < FieldCount) {
				active_tab = fields[static_cast<size_t>(field_index)].tab;
				std::vector<int> visible = visibleFields();
				selected = 0;
				for (size_t i = 0; i < visible.size(); ++i) {
					if (visible[i] == field_index) {
						selected = static_cast<int>(i);
						break;
					}
				}
				if (fields[static_cast<size_t>(field_index)].text != nullptr) {
					cursor = fields[static_cast<size_t>(field_index)].text->size();
				} else {
					cursor = 0;
				}
				scroll_offset = 0;
			}
			return false;
		};
		auto parseInteger = [&](const std::string &raw, int minimum, int maximum,
		                        int &result) -> bool {
			std::string cleaned = trimValue(raw);
			try {
				size_t used = 0;
				int parsed = std::stoi(cleaned, &used);
				if (used != cleaned.size() || parsed < minimum || parsed > maximum) {
					return false;
				}
				result = parsed;
				return true;
			} catch (...) {
				return false;
			}
		};

		int new_connect_timeout = 0;
		int new_transfer_timeout = 0;
		int new_max_redirects = 0;
		int new_max_response = 0;
		int new_history_limit = 0;
		int new_tab_width = 0;
		int new_page_width = 0;
		int new_tor_proxy_port = config.tor_proxy_port;
		if (!parseInteger(connect_timeout, 1, 3600, new_connect_timeout)) {
			return fail(FieldConnectTimeout, "Connect timeout must be 1..3600 seconds");
		}
		if (!parseInteger(transfer_timeout, 1, 86400, new_transfer_timeout)) {
			return fail(FieldTransferTimeout, "Transfer timeout must be 1..86400 seconds");
		}
		if (!parseInteger(max_redirects, 0, 100, new_max_redirects)) {
			return fail(FieldMaxRedirects, "Max redirects must be 0..100");
		}
		if (!parseInteger(max_response_mb, 1, 4096, new_max_response)) {
			return fail(FieldMaxResponse, "Max response must be 1..4096 MiB");
		}
		if (!parseInteger(history_limit, 1, 1000000, new_history_limit)) {
			return fail(FieldHistoryLimit, "History limit must be 1..1000000");
		}
		if (!parseInteger(tab_width, 1, 16, new_tab_width)) {
			return fail(FieldTabWidth, "Tab width must be 1..16");
		}
		if (!parseInteger(page_width, 0, 1000, new_page_width)) {
			return fail(FieldPageWidth, "Page width must be 0..1000 (0 = auto)");
		}
		std::string trimmed_agent = trimValue(user_agent);
		if (trimmed_agent.empty()) {
			return fail(FieldUserAgent, "User agent cannot be empty");
		}
		std::string new_tor_proxy_host = config.tor_proxy_host;
		std::string new_tor_manual_bridges = tor_manual_bridges;
		if (tor_enabled) {
			new_tor_proxy_host = trimValue(tor_proxy_host);
			bool valid_host = !new_tor_proxy_host.empty() &&
				new_tor_proxy_host != "0.0.0.0" &&
				new_tor_proxy_host != "::" &&
				new_tor_proxy_host != "[::]";
			for (unsigned char c : new_tor_proxy_host) {
				if (!std::isalnum(c) && c != '.' && c != '-' && c != '_' &&
				    c != ':' && c != '[' && c != ']') {
					valid_host = false;
					break;
				}
			}
			if (!valid_host) {
				return fail(FieldTorProxyHost, "Tor proxy host is invalid");
			}
			if (!parseInteger(tor_proxy_port, 1, 65535, new_tor_proxy_port)) {
				return fail(FieldTorProxyPort, "Tor proxy port must be 1..65535");
			}
			if (bridgeKeys[bridge_index] == "manual") {
				std::string bridge_error;
				new_tor_manual_bridges =
					normalize_bridge_lines(tor_manual_bridges, bridge_error);
				if (!bridge_error.empty()) {
					return fail(FieldTorManualBridges,
					            "Manual bridges: " + bridge_error);
				}
			}
		}

		Config updated = config;
		updated.homepage = trimValue(homepage);
		updated.download_dir = trimValue(download_dir);
		updated.user_agent = trimmed_agent;
		updated.http_version = versionKeys[version_index];
		updated.connect_timeout = new_connect_timeout;
		updated.transfer_timeout = new_transfer_timeout;
		updated.max_redirects = new_max_redirects;
		updated.max_response_mb = new_max_response;
		updated.allow_private_addresses = allow_private_addresses;
		updated.tor_enabled = tor_enabled;
		updated.tor_proxy_host = new_tor_proxy_host;
		updated.tor_proxy_port = new_tor_proxy_port;
		updated.tor_bridge_mode = bridgeKeys[bridge_index];
		updated.tor_manual_bridges = new_tor_manual_bridges;
		updated.protocols.ftp = enable_ftp;
		updated.protocols.sftp = enable_sftp;
		updated.protocols.gopher = enable_gopher;
		updated.protocols.gemini = enable_gemini;
		updated.protocols.spartan = enable_spartan;
		updated.protocols.finger = enable_finger;
		updated.protocols.file = enable_file;
		updated.protocols.smb = enable_smb;
		updated.protocols.directory_listing = directory_listing;
		updated.protocols.show_hidden_files = show_hidden_files;
		updated.save_history = save_history;
		updated.history_limit = new_history_limit;
		updated.theme = themeKeys[theme_index];
		updated.link_color = colorKeys[link_color_index];
		updated.fragment_color = colorKeys[fragment_color_index];
		updated.control_color = colorKeys[control_color_index];
		updated.accent_color = colorKeys[accent_color_index];
		updated.selection_fg = colorKeys[selection_fg_index];
		updated.selection_bg = colorKeys[selection_bg_index];
		updated.status_fg = colorKeys[status_fg_index];
		updated.status_bg = colorKeys[status_bg_index];
		updated.show_logo = show_logo;
		updated.underline_links = underline_links;
		updated.status_hints = status_hints;
		updated.tab_width = new_tab_width;
		updated.page_width = new_page_width;
		if (!updated.save()) {
			error = "Failed to save config file";
			return false;
		}
		config = updated;
		return true;
	};

	curs_set(0);

	while (true) {
		erase();
		const int height = LINES;
		const int width = COLS;

		std::vector<int> visible = visibleFields();
		const int visible_count = static_cast<int>(visible.size());
		const int save_index = visible_count;
		const int cancel_index = visible_count + 1;
		const int item_count = visible_count + 2;
		if (selected >= item_count) {
			selected = visible_count > 0 ? 0 : save_index;
		}

		int panel_w = std::min(width, std::min(78, std::max(36, width - 4)));
		int panel_h = std::min(height, 24);
		int px = std::max(0, (width - panel_w) / 2);
		int py = std::max(0, (height - panel_h) / 2);

		auto put = [&](int y, int x, const std::string &text, int max_width,
		               attr_t attributes = A_NORMAL, short pair = 0) {
			if (y < 0 || y >= height || x < 0 || x >= width || max_width <= 0) {
				return;
			}
			if (has_colors_ && pair != 0) {
				attron(COLOR_PAIR(pair));
			}
			attron(attributes);
			std::string shown = tui_detail::truncateToWidth(
				text, std::min(max_width, width - x));
			mvaddnstr(y, x, shown.c_str(), static_cast<int>(shown.size()));
			attroff(attributes);
			if (has_colors_ && pair != 0) {
				attroff(COLOR_PAIR(pair));
			}
		};

		auto borderChar = [&](int y, int x, chtype ch) {
			if (y < 0 || y >= height || x < 0 || x >= width) {
				return;
			}
			if (has_colors_) {
				attron(COLOR_PAIR(4));
			}
			mvaddch(y, x, ch);
			if (has_colors_) {
				attroff(COLOR_PAIR(4));
			}
		};

		if (panel_w >= 2 && panel_h >= 2) {
			borderChar(py, px, ACS_ULCORNER);
			for (int x = px + 1; x < px + panel_w - 1; ++x) {
				borderChar(py, x, ACS_HLINE);
			}
			borderChar(py, px + panel_w - 1, ACS_URCORNER);

			borderChar(py + panel_h - 1, px, ACS_LLCORNER);
			for (int x = px + 1; x < px + panel_w - 1; ++x) {
				borderChar(py + panel_h - 1, x, ACS_HLINE);
			}
			borderChar(py + panel_h - 1, px + panel_w - 1, ACS_LRCORNER);

			for (int y = py + 1; y < py + panel_h - 1; ++y) {
				borderChar(y, px, ACS_VLINE);
				borderChar(y, px + panel_w - 1, ACS_VLINE);
			}
		}

		put(py, px + 2, " Settings ", panel_w - 4, A_BOLD, 4);
		std::string path_line = "File: " + config.path;
		put(py + 1, px + 2, path_line, panel_w - 4, A_DIM, 4);

		const attr_t active_attr = has_colors_ ? A_BOLD : A_REVERSE;
		int tab_x = px + 2;
		for (int tab = 0; tab < TabCount; ++tab) {
			std::string label = std::string(tab == active_tab ? "[ " : "  ") +
				tabNames[tab] + (tab == active_tab ? " ]" : "  ");
			int tab_width_px = static_cast<int>(label.size());
			if (tab_x + tab_width_px > px + panel_w - 2) {
				break;
			}
			put(py + 2, tab_x, label, tab_width_px,
			    tab == active_tab ? active_attr : A_NORMAL,
			    tab == active_tab ? 3 : 4);
			tab_x += tab_width_px;
		}

		const int label_x = px + 2;
		const int label_w = std::clamp(panel_w - 26, 10, 22);
		const int box_x = label_x + label_w + 1;
		const int box_w = std::max(3, (px + panel_w - 2) - box_x);
		const int inner_w = std::max(1, box_w - 2);
		const int field_area_y = py + 4;
		const int button_row = py + panel_h - 4;
		const int field_rows = std::max(1, button_row - field_area_y);

		auto fieldHeight = [&](int field_index) {
			const Field &field = fields[static_cast<size_t>(field_index)];
			if (field.kind != FieldKind::Multiline || field.text == nullptr) {
				return 1;
			}
			int line_count = static_cast<int>(splitValueLines(*field.text).size());
			return std::clamp(line_count, 1, std::min(4, field_rows));
		};
		if (selected < visible_count) {
			if (selected < scroll_offset) {
				scroll_offset = selected;
			}
			while (scroll_offset < selected) {
				int used_rows = 0;
				for (int position = scroll_offset; position <= selected; ++position) {
					used_rows += fieldHeight(visible[static_cast<size_t>(position)]);
				}
				if (used_rows <= field_rows) {
					break;
				}
				++scroll_offset;
			}
		}
		scroll_offset = std::clamp(scroll_offset, 0, std::max(0, visible_count - 1));

		auto putPaddedLabel = [&](int row, const std::string &label, bool active) {
			std::string padded = label;
			if (static_cast<int>(padded.size()) < label_w) {
				padded.append(static_cast<size_t>(label_w - static_cast<int>(padded.size())), ' ');
			}
			put(row, label_x, padded, label_w, active ? active_attr : A_NORMAL,
			    active ? 3 : 4);
		};
		auto putWideValue = [&](int row, int col, const std::wstring &shown,
		                       bool active) {
			if (row < 0 || row >= height || col < 0 || col >= width) {
				return;
			}
			if (has_colors_) {
				attron(COLOR_PAIR(active ? 3 : 5));
			}
			attron(active ? active_attr : A_NORMAL);
			mvaddnwstr(row, col, shown.c_str(), inner_w);
			attroff(active ? active_attr : A_NORMAL);
			if (has_colors_) {
				attroff(COLOR_PAIR(active ? 3 : 5));
			}
		};

		int cursor_x = 0;
		int cursor_y = 0;
		int row = field_area_y;
		for (int position = scroll_offset; position < visible_count; ++position) {
			int field_index = visible[static_cast<size_t>(position)];
			bool active = selected == position;
			const Field &field = fields[static_cast<size_t>(field_index)];
			int height_rows = fieldHeight(field_index);
			if (row + height_rows > field_area_y + field_rows) {
				break;
			}

			if (field.kind == FieldKind::Toggle) {
				putPaddedLabel(row, field.label, active);
				bool on = field.toggle != nullptr && *field.toggle;
				std::string toggle = std::string(on ? "[x] " : "[ ] ") +
					(on ? "enabled" : "disabled");
				put(row, box_x, toggle, inner_w + 2, active ? active_attr : A_NORMAL,
				    active ? 3 : 5);
				++row;
				continue;
			}

			if (field.kind == FieldKind::Choice) {
				putPaddedLabel(row, field.label, active);
				std::string choice;
				if (field.choice_labels != nullptr && field.choice_index != nullptr &&
				    *field.choice_index < field.choice_labels->size()) {
					choice = "< " + (*field.choice_labels)[*field.choice_index] + " >";
				}
				put(row, box_x, "[", 1, active ? active_attr : A_NORMAL, active ? 3 : 5);
				put(row, box_x + 1, choice, inner_w, active ? active_attr : A_NORMAL,
				    active ? 3 : 5);
				put(row, box_x + 1 + inner_w, "]", 1, active ? active_attr : A_NORMAL,
				    active ? 3 : 5);
				++row;
				continue;
			}

			if (field.kind == FieldKind::Multiline && field.text != nullptr) {
				std::string &value = *field.text;
				std::vector<LineRange> lines = splitValueLines(value);
				int total_lines = static_cast<int>(lines.size());
				int shown_lines = std::min(height_rows, total_lines);
				int active_line = 0;
				size_t active_offset = 0;
				if (active) {
					for (int i = 0; i < total_lines; ++i) {
						size_t start = lines[static_cast<size_t>(i)].start;
						size_t end = lines[static_cast<size_t>(i)].end;
						if (cursor <= end || i == total_lines - 1) {
							active_line = i;
							active_offset = cursor > start ? cursor - start : 0;
							break;
						}
					}
				}
				int first_line = 0;
				if (total_lines > shown_lines && active) {
					first_line = std::clamp(active_line - shown_lines + 1, 0,
					                        total_lines - shown_lines);
				}
				for (int shown_index = 0; shown_index < shown_lines; ++shown_index) {
					int line_index = first_line + shown_index;
					int current_row = row + shown_index;
					if (shown_index == 0) {
						putPaddedLabel(current_row, field.label, active);
					}
					put(current_row, box_x, shown_index == 0 ? "[" : "|", 1,
					    active ? active_attr : A_NORMAL, active ? 3 : 5);
					const LineRange &range = lines[static_cast<size_t>(line_index)];
					std::string line = value.substr(range.start, range.end - range.start);
					bool line_active = active && line_index == active_line;
					int value_cursor_col = 0;
					std::wstring shown = visibleValue(
						line, inner_w, line_active ? active_offset : line.size(),
						line_active, value_cursor_col);
					putWideValue(current_row, box_x + 1, shown, line_active);
					if (line_active) {
						cursor_x = box_x + 1 + value_cursor_col;
						cursor_y = current_row;
					}
					put(current_row, box_x + 1 + inner_w,
					    shown_index == shown_lines - 1 ? "]" : "|", 1,
					    active ? active_attr : A_NORMAL, active ? 3 : 5);
				}
				row += height_rows;
				continue;
			}

			if (field.text != nullptr) {
				putPaddedLabel(row, field.label, active);
				std::string &value = *field.text;
				int value_cursor_col = 0;
				std::wstring shown = visibleValue(value, inner_w,
					active ? cursor : value.size(), active, value_cursor_col);
				put(row, box_x, "[", 1, active ? active_attr : A_NORMAL, active ? 3 : 5);
				putWideValue(row, box_x + 1, shown, active);
				if (active) {
					cursor_x = box_x + 1 + value_cursor_col;
					cursor_y = row;
				}
				put(row, box_x + 1 + inner_w, "]", 1, active ? active_attr : A_NORMAL,
				    active ? 3 : 5);
				++row;
			}
		}

		const std::string save_label = "[ Save ]";
		const std::string cancel_label = "[ Cancel ]";
		int button_total = static_cast<int>(save_label.size() + cancel_label.size()) + 3;
		int save_x = px + std::max(2, (panel_w - button_total) / 2);
		int cancel_x = save_x + static_cast<int>(save_label.size()) + 3;
		put(button_row, save_x, save_label, static_cast<int>(save_label.size()),
		    selected == save_index ? active_attr : A_NORMAL,
		    selected == save_index ? 3 : 5);
		put(button_row, cancel_x, cancel_label, static_cast<int>(cancel_label.size()),
		    selected == cancel_index ? active_attr : A_NORMAL,
		    selected == cancel_index ? 3 : 5);

		const std::string hint1 =
			"PgUp/PgDn: tabs | Tab: fields | Enter: save | Esc: cancel";
		const std::string hint2 =
			"Left/Right: cursor/change | Space: toggle | Ctrl-U: clear";
		const std::string hint_multiline =
			"Enter: newline | Ctrl-S: save | Left/Right: cursor | Ctrl-U: clear";
		bool multiline_active = false;
		if (selected < visible_count) {
			const Field &active_field =
				fields[static_cast<size_t>(visible[static_cast<size_t>(selected)])];
			multiline_active = active_field.kind == FieldKind::Multiline;
		}
		int hint_row = button_row + 1;
		put(hint_row, px + 2, hint1, panel_w - 4, A_DIM, 4);
		if (!error.empty()) {
			put(hint_row + 1, px + 2, error, panel_w - 4, A_BOLD, 2);
		} else {
			put(hint_row + 1, px + 2,
			    multiline_active ? hint_multiline : hint2, panel_w - 4, A_DIM, 4);
		}

		if (selected < visible_count && cursor_y >= 0 && cursor_y < height) {
			const Field &active_field =
				fields[static_cast<size_t>(visible[static_cast<size_t>(selected)])];
			if (active_field.kind == FieldKind::Text ||
			    active_field.kind == FieldKind::Integer ||
			    active_field.kind == FieldKind::Multiline) {
				curs_set(1);
				move(cursor_y, std::clamp(cursor_x, 0, std::max(0, width - 1)));
			} else {
				curs_set(0);
			}
		} else {
			curs_set(0);
		}
		refresh();

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			curs_set(0);
			return false;
		}
		error.clear();

		if (ch == 27) {
			curs_set(0);
			return false;
		}
		if (ch == KEY_RESIZE) {
			continue;
		}
		if (ch == KEY_PPAGE || ch == 2 || ch == KEY_NPAGE || ch == 6) {
			int direction = (ch == KEY_PPAGE || ch == 2) ? -1 : 1;
			active_tab = (active_tab + direction + TabCount) % TabCount;
			selected = 0;
			scroll_offset = 0;
			continue;
		}
		if (ch == L'\t' || ch == KEY_DOWN) {
			selected = (selected + 1) % item_count;
			if (selected < visible_count) {
				const Field &field =
					fields[static_cast<size_t>(visible[static_cast<size_t>(selected)])];
				if (field.text != nullptr) {
					cursor = field.text->size();
				}
			}
			continue;
		}
		if (ch == KEY_BTAB || ch == KEY_UP) {
			selected = (selected + item_count - 1) % item_count;
			if (selected < visible_count) {
				const Field &field =
					fields[static_cast<size_t>(visible[static_cast<size_t>(selected)])];
				if (field.text != nullptr) {
					cursor = field.text->size();
				}
			}
			continue;
		}

		if (selected < visible_count) {
			int field_index = visible[static_cast<size_t>(selected)];
			Field &field = fields[static_cast<size_t>(field_index)];
			if (field.kind == FieldKind::Text || field.kind == FieldKind::Integer ||
			    field.kind == FieldKind::Multiline) {
				std::string &value = *field.text;
				if (ch == KEY_LEFT) {
					moveCursorLeft(value, cursor);
					continue;
				}
				if (ch == KEY_RIGHT) {
					moveCursorRight(value, cursor);
					continue;
				}
				if (ch == KEY_HOME) {
					cursor = 0;
					continue;
				}
				if (ch == KEY_END) {
					cursor = value.size();
					continue;
				}
				if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
					erasePreviousChar(value, cursor);
					continue;
				}
				if (ch == KEY_DC) {
					eraseNextChar(value, cursor);
					continue;
				}
				if (ch == 21) { // Ctrl-U
					value.clear();
					cursor = 0;
					continue;
				}
				if (ch == 19) { // Ctrl-S
					if (saveSettings()) {
						curs_set(0);
						return true;
					}
					continue;
				}
				if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
					if (field.kind == FieldKind::Multiline) {
						value.insert(cursor, 1, '\n');
						++cursor;
						continue;
					}
					if (saveSettings()) {
						curs_set(0);
						return true;
					}
					continue;
				}
				if (ch >= KEY_MIN && ch <= KEY_MAX) {
					continue;
				}
				if (field.kind == FieldKind::Integer) {
					if (ch >= L'0' && ch <= L'9' && value.size() < 9) {
						value.insert(cursor, 1, static_cast<char>(ch));
						++cursor;
					}
					continue;
				}
				if (ch >= 32 && ch < 127) {
					value.insert(cursor, 1, static_cast<char>(ch));
					++cursor;
				} else if (ch > 127) {
					std::string encoded = tui_detail::encodeUtf8(static_cast<wchar_t>(ch));
					value.insert(cursor, encoded);
					cursor += encoded.size();
				}
				continue;
			}

			if (field.kind == FieldKind::Choice) {
				const size_t count = field.choices != nullptr ? field.choices->size() : 0;
				if (count > 0) {
					if (ch == KEY_LEFT) {
						*field.choice_index = (*field.choice_index + count - 1) % count;
						continue;
					}
					if (ch == KEY_RIGHT || ch == L' ') {
						*field.choice_index = (*field.choice_index + 1) % count;
						continue;
					}
				}
				if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
					if (saveSettings()) {
						curs_set(0);
						return true;
					}
				}
				continue;
			}

			if (field.toggle != nullptr) {
				if (ch == KEY_LEFT || ch == KEY_RIGHT || ch == L' ') {
					*field.toggle = !*field.toggle;
					if (field_index == FieldTorEnabled && !tor_enabled) {
						selected = 0;
						scroll_offset = 0;
					}
					continue;
				}
				if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
					if (saveSettings()) {
						curs_set(0);
						return true;
					}
				}
			}
			continue;
		}

		if (ch == KEY_LEFT || ch == KEY_RIGHT) {
			selected = selected == save_index ? cancel_index : save_index;
			continue;
		}
		if (ch == L' ' && (selected == save_index || selected == cancel_index)) {
			if (selected == cancel_index) {
				curs_set(0);
				return false;
			}
			if (saveSettings()) {
				curs_set(0);
				return true;
			}
			continue;
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			if (selected == cancel_index) {
				curs_set(0);
				return false;
			}
			if (saveSettings()) {
				curs_set(0);
				return true;
			}
			continue;
		}
		if (ch == L'q') {
			curs_set(0);
			return false;
		}
	}
}
