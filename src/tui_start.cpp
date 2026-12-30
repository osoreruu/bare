#include "tui.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <string>

using namespace tui_detail;

std::string Tui::startScreen(const std::string &initial) {
	static const char *logo[] = {
		" ____                 ",
		"| __ )  __ _ _ __ ___ ",
		"|  _ \\ / _` | '__/ _ \\",
		"| |_) | (_| | | |  __/",
		"|____/ \\__,_|_|  \\___|"
	};
	static constexpr int logo_width = 22;
	static constexpr int logo_height = 5;

	std::string input = initial;
	curs_set(1);

	auto draw = [&]() {
		erase();
		const int height = LINES;
		const int width = COLS;

		int logo_y = std::max(1, height / 2 - (show_logo_ ? 7 : 3));
		int logo_x = std::max(0, (width - logo_width) / 2);
		if (show_logo_) {
			for (int row = 0; row < logo_height; ++row) {
				if (has_colors_) {
					attron(COLOR_PAIR(4));
				}
				attron(A_BOLD);
				mvaddnstr(logo_y + row, logo_x, logo[row], std::max(0, width - logo_x));
				attroff(A_BOLD);
				if (has_colors_) {
					attroff(COLOR_PAIR(4));
				}
			}
		}

		const std::string subtitle = "terminal web browser";
		int subtitle_y = show_logo_ ? logo_y + logo_height + 1 : logo_y;
		int subtitle_x = std::max(0, (width - displayWidth(subtitle)) / 2);
		if (subtitle_y < height - 4) {
			attron(A_DIM);
			mvaddnstr(subtitle_y, subtitle_x, subtitle.c_str(), std::max(0, width - subtitle_x));
			attroff(A_DIM);
		}

		const std::string label = "URL > ";
		const int label_width = displayWidth(label);
		int field_width = std::min(std::max(20, width - 8), 64);
		int field_x = std::max(0, (width - field_width) / 2);
		int field_y = subtitle_y + 2;
		if (field_y >= height - 2) {
			field_y = std::max(0, height - 3);
		}

		if (has_colors_) {
			attron(COLOR_PAIR(6));
		} else {
			attron(A_REVERSE);
		}
		mvhline(field_y, field_x, ' ', field_width);
		mvaddnstr(field_y, field_x + 1, label.c_str(), std::max(0, field_width - 2));

		int input_width = std::max(1, field_width - label_width - 2);
		int visible_width = 0;
		std::string visible = tailToWidth(input, input_width, visible_width);
		mvaddnstr(field_y, field_x + 1 + label_width, visible.c_str(),
		          static_cast<int>(visible.size()));
		if (has_colors_) {
			attroff(COLOR_PAIR(6));
		} else {
			attroff(A_REVERSE);
		}

		const std::string hint = "Enter - open   |   Esc - quit";
		int hint_x = std::max(0, (width - displayWidth(hint)) / 2);
		if (height >= 1) {
			attron(A_DIM);
			mvaddnstr(height - 1, hint_x, hint.c_str(), std::max(0, width - hint_x));
			attroff(A_DIM);
		}
		move(field_y, std::clamp(field_x + 1 + label_width + visible_width,
		                         0, std::max(0, width - 1)));
		refresh();
	};

	while (true) {
		draw();
		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			curs_set(0);
			return {};
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			if (!input.empty()) {
				curs_set(0);
				return input;
			}
			continue;
		}
		if (ch == 27) {
			curs_set(0);
			return {};
		}
		if (ch == KEY_RESIZE) {
			continue;
		}
		if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
			while (!input.empty() &&
			       (static_cast<unsigned char>(input.back()) & 0xC0) == 0x80) {
				input.pop_back();
			}
			if (!input.empty()) {
				input.pop_back();
			}
			continue;
		}
		if (ch >= KEY_MIN && ch <= KEY_MAX) {
			continue;
		}
		if (ch >= 32 && ch < 127) {
			input.push_back(static_cast<char>(ch));
		} else if (ch > 127) {
			input += encodeUtf8(static_cast<wchar_t>(ch));
		}
	}
}
