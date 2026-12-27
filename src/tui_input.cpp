#include "tui_input.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <string>

std::string tuiPromptInput(const std::string &label, std::string buffer, bool *cancelled) {
	if (cancelled != nullptr) {
		*cancelled = false;
	}
	curs_set(1);
	while (true) {
		move(LINES - 1, 0);
		clrtoeol();
		attron(A_REVERSE);
		mvaddstr(LINES - 1, 0, label.c_str());
		attroff(A_REVERSE);
		int label_width = static_cast<int>(label.size());
		mvaddnstr(LINES - 1, label_width, buffer.c_str(), std::max(0, COLS - label_width - 1));
		move(LINES - 1, std::min(COLS - 1, label_width + static_cast<int>(buffer.size())));
		refresh();

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			continue;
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
