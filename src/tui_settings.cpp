#include "tui.h"
#include "config.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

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
		if (display < 0x20 || (display >= 0x7F && display <= 0x9F)) {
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
	static const char *labels[] = {
		"Homepage", "Download dir", "History limit", "HTTP version", "Save history"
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

	std::vector<std::string> values = {
		config.homepage,
		config.download_dir,
		std::to_string(config.history_limit),
		config.http_version
	};
	int selected = 0;
	size_t cursor = values[0].size();
	bool save_history = config.save_history;
	std::string error;

	size_t version_index = 0;
	for (size_t i = 0; i < versionKeys.size(); ++i) {
		if (versionKeys[i] == config.http_version) {
			version_index = i;
			break;
		}
	}

	auto saveSettings = [&]() -> bool {
		std::string limit_text = trimValue(values[2]);
		int limit = 0;
		try {
			size_t used = 0;
			limit = std::stoi(limit_text, &used);
			if (used != limit_text.size() || limit <= 0) {
				throw std::invalid_argument("bad limit");
			}
		} catch (...) {
			error = "History limit must be a positive number";
			selected = 2;
			cursor = values[2].size();
			return false;
		}

		Config updated = config;
		updated.homepage = trimValue(values[0]);
		updated.download_dir = trimValue(values[1]);
		updated.history_limit = limit;
		updated.save_history = save_history;
		updated.http_version = versionKeys[version_index];
		if (!updated.save()) {
			error = "Failed to save config file";
			return false;
		}
		config = updated;
		return true;
	};

	const int save_index = 5;
	const int cancel_index = 6;
	const int item_count = 7;

	curs_set(0);

	while (true) {
		erase();
		const int height = LINES;
		const int width = COLS;

		int panel_w = std::min(width, std::min(74, std::max(32, width - 4)));
		int panel_h = std::min(height, 12);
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
				attron(COLOR_PAIR(1));
			}
			mvaddch(y, x, ch);
			if (has_colors_) {
				attroff(COLOR_PAIR(1));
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

		put(py, px + 2, " Settings ", panel_w - 4, A_BOLD, 1);
		std::string path_line = "File: " + config.path;
		put(py + 1, px + 2, path_line, panel_w - 4, A_DIM, 1);

		const int label_x = px + 2;
		const int label_w = 16;
		const int box_x = label_x + label_w + 1;
		const int box_w = std::max(3, (px + panel_w - 2) - box_x);
		const int inner_w = std::max(1, box_w - 2);
		int cursor_x = 0;
		int cursor_y = 0;

		for (int i = 0; i < 5; ++i) {
			int row = py + 2 + i;
			bool active = selected == i;
			std::string label = labels[i];
			if (static_cast<int>(label.size()) < label_w) {
				label.append(static_cast<size_t>(label_w - static_cast<int>(label.size())), ' ');
			}
			put(row, label_x, label, label_w, active ? A_BOLD : A_NORMAL, 4);

			if (i == 4) {
				std::string toggle = std::string(save_history ? "[x] " : "[ ] ") +
					(save_history ? "enabled" : "disabled");
				put(row, box_x, toggle, inner_w + 2, active ? A_BOLD : A_NORMAL,
				    active ? 3 : 1);
				continue;
			}

			put(row, box_x, "[", 1, active ? A_BOLD : A_NORMAL,
			    active ? 3 : 1);
			if (i < 3) {
				int value_cursor_col = 0;
				std::wstring shown = visibleValue(values[i], inner_w,
					active ? cursor : values[i].size(), active, value_cursor_col);
				if (row >= 0 && row < height && box_x + 1 >= 0 && box_x + 1 < width) {
					if (has_colors_) {
						attron(COLOR_PAIR(active ? 3 : 1));
					}
					attron(active ? A_BOLD : A_NORMAL);
					mvaddnwstr(row, box_x + 1, shown.c_str(), inner_w);
					attroff(active ? A_BOLD : A_NORMAL);
					if (has_colors_) {
						attroff(COLOR_PAIR(active ? 3 : 1));
					}
				}
				if (active) {
					cursor_x = box_x + 1 + value_cursor_col;
					cursor_y = row;
				}
			} else {
				std::string choice = "< " + versionLabels[version_index] + " >";
				put(row, box_x + 1, choice, inner_w, active ? A_BOLD : A_NORMAL,
				    active ? 3 : 1);
			}
			put(row, box_x + 1 + inner_w, "]", 1, active ? A_BOLD : A_NORMAL,
			    active ? 3 : 1);
		}

		const std::string save_label = "[ Save ]";
		const std::string cancel_label = "[ Cancel ]";
		int button_total = static_cast<int>(save_label.size() + cancel_label.size()) + 3;
		int save_x = px + std::max(2, (panel_w - button_total) / 2);
		int cancel_x = save_x + static_cast<int>(save_label.size()) + 3;
		put(py + 8, save_x, save_label, static_cast<int>(save_label.size()),
		    selected == save_index ? A_BOLD : A_NORMAL,
		    selected == save_index ? 3 : 1);
		put(py + 8, cancel_x, cancel_label, static_cast<int>(cancel_label.size()),
		    selected == cancel_index ? A_BOLD : A_NORMAL,
		    selected == cancel_index ? 3 : 1);

		const std::string hint1 =
			"Tab/Up/Down: fields | Enter: save | Esc: cancel";
		const std::string hint2 =
			"Left/Right: cursor/change | Space: toggle | Ctrl-U: clear field";
		put(py + 9, px + 2, hint1, panel_w - 4, A_DIM, 1);
		if (!error.empty()) {
			put(py + 10, px + 2, error, panel_w - 4, A_BOLD, 2);
		} else {
			put(py + 10, px + 2, hint2, panel_w - 4, A_DIM, 1);
		}

		if (selected <= 2 && cursor_y >= 0 && cursor_y < height) {
			curs_set(1);
			move(cursor_y, std::clamp(cursor_x, 0, std::max(0, width - 1)));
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
		if (ch == L'\t' || ch == KEY_DOWN) {
			selected = (selected + 1) % item_count;
			if (selected <= 2) {
				cursor = values[selected].size();
			}
			continue;
		}
		if (ch == KEY_BTAB || ch == KEY_UP) {
			selected = (selected + item_count - 1) % item_count;
			if (selected <= 2) {
				cursor = values[selected].size();
			}
			continue;
		}

		if (selected <= 2) {
			std::string &value = values[selected];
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
			if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
				if (saveSettings()) {
					curs_set(0);
					return true;
				}
				continue;
			}
			if (ch >= KEY_MIN && ch <= KEY_MAX) {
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

		if (selected == 3) {
			const size_t count = versionKeys.size();
			if (ch == KEY_LEFT) {
				version_index = (version_index + count - 1) % count;
				continue;
			}
			if (ch == KEY_RIGHT || ch == L' ') {
				version_index = (version_index + 1) % count;
				continue;
			}
			if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
				if (saveSettings()) {
					curs_set(0);
					return true;
				}
				continue;
			}
			continue;
		}

		if (selected == 4) {
			if (ch == KEY_LEFT || ch == KEY_RIGHT || ch == L' ') {
				save_history = !save_history;
				continue;
			}
			if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
				if (saveSettings()) {
					curs_set(0);
					return true;
				}
				continue;
			}
			continue;
		}

		if (ch == KEY_LEFT || ch == KEY_RIGHT) {
			selected = selected == save_index ? cancel_index : save_index;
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
