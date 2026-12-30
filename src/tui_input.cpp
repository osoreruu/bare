#include "tui_input.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <string>

static std::string maskedValue(const std::string &buffer) {
	std::string result;
	for (size_t pos = 0; pos < buffer.size();) {
		tui_detail::DecodedChar decoded = tui_detail::decodeUtf8(buffer, pos);
		pos += decoded.length;
		result.push_back('*');
	}
	return result;
}

std::string tuiPromptInput(const std::string &label, std::string buffer, bool *cancelled,
                           bool mask, bool hasColors) {
	if (cancelled != nullptr) {
		*cancelled = false;
	}
	curs_set(1);
	while (true) {
		if (hasColors) {
			attron(COLOR_PAIR(6));
		} else {
			attron(A_REVERSE);
		}
		mvhline(LINES - 1, 0, ' ', COLS);
		std::string shown_label = tui_detail::truncateToWidth(label, std::max(0, COLS - 1));
		mvaddnstr(LINES - 1, 0, shown_label.c_str(), static_cast<int>(shown_label.size()));
		int label_width = tui_detail::displayWidth(shown_label);
		int available = std::max(1, COLS - label_width - 1);
		int used_width = 0;
		std::string display = mask ? maskedValue(buffer) : buffer;
		std::string visible = tui_detail::tailToWidth(display, available, used_width);
		mvaddnstr(LINES - 1, label_width, visible.c_str(), static_cast<int>(visible.size()));
		if (hasColors) {
			attroff(COLOR_PAIR(6));
		} else {
			attroff(A_REVERSE);
		}
		move(LINES - 1, std::min(std::max(0, COLS - 1), label_width + used_width));
		refresh();

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			curs_set(0);
			if (cancelled != nullptr) {
				*cancelled = true;
			}
			return {};
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			curs_set(0);
			return buffer;
		}
		if (ch == 27) {
			curs_set(0);
			if (cancelled != nullptr) {
				*cancelled = true;
			}
			return {};
		}
		if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
			while (!buffer.empty() &&
			       (static_cast<unsigned char>(buffer.back()) & 0xC0) == 0x80) {
				buffer.pop_back();
			}
			if (!buffer.empty()) {
				buffer.pop_back();
			}
			continue;
		}
		if (ch >= KEY_MIN && ch <= KEY_MAX) {
			continue;
		}
		if (ch >= 32 && ch < 127) {
			buffer.push_back(static_cast<char>(ch));
		} else if (ch > 127) {
			buffer += tui_detail::encodeUtf8(static_cast<wchar_t>(ch));
		}
	}
}
