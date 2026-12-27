#include "tui_dialogs.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <string>
#include <vector>

std::string tuiBrowseList(const std::string &title,
                          const std::function<const std::vector<std::string> &()> &getItems,
                          const std::function<void(size_t)> &removeAt,
                          bool hasColors) {
	int selected_item = 0;
	int item_top = 0;

	while (true) {
		const std::vector<std::string> &items = getItems();
		if (items.empty()) {
			return {};
		}
		if (selected_item >= static_cast<int>(items.size())) {
			selected_item = static_cast<int>(items.size()) - 1;
		}

		const int height = LINES;
		const int width = COLS;
		const int rows = std::max(1, height - 2);
		if (selected_item < item_top) {
			item_top = selected_item;
		} else if (selected_item >= item_top + rows) {
			item_top = selected_item - rows + 1;
		}
		item_top = std::max(0, item_top);

		erase();
		attron(A_REVERSE);
		std::string header = tui_detail::truncateToWidth(
			" " + title + " ", std::max(0, width - 1));
		mvaddnstr(0, 0, header.c_str(), static_cast<int>(header.size()));
		attroff(A_REVERSE);

		for (int row = 0; row < rows; ++row) {
			int index = item_top + row;
			if (index >= static_cast<int>(items.size())) {
				break;
			}
			attr_t attributes = A_NORMAL;
			short pair = 0;
			if (index == selected_item) {
				attributes = A_BOLD;
				pair = 3;
			}
			if (hasColors && pair != 0) {
				attron(COLOR_PAIR(pair));
			}
			attron(attributes);
			std::string line = tui_detail::truncateToWidth(
				items[static_cast<size_t>(index)], std::max(0, width - 1));
			mvaddnstr(row + 1, 0, line.c_str(), static_cast<int>(line.size()));
			attroff(attributes);
			if (hasColors && pair != 0) {
				attroff(COLOR_PAIR(pair));
			}
		}

		move(height - 1, 0);
		clrtoeol();
		attron(A_REVERSE);
		std::string hint = tui_detail::truncateToWidth(
			" Enter open | d delete | Esc cancel ", std::max(0, width - 1));
		mvaddnstr(height - 1, 0, hint.c_str(), static_cast<int>(hint.size()));
		attroff(A_REVERSE);
		refresh();

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			return {};
		}
		if (ch == 27 || ch == L'q') {
			return {};
		}
		if (ch == KEY_UP || ch == L'k') {
			--selected_item;
			if (selected_item < 0) {
				selected_item = static_cast<int>(items.size()) - 1;
			}
			continue;
		}
		if (ch == KEY_DOWN || ch == L'j') {
			++selected_item;
			if (selected_item >= static_cast<int>(items.size())) {
				selected_item = 0;
			}
			continue;
		}
		if (ch == KEY_HOME) {
			selected_item = 0;
			continue;
		}
		if (ch == KEY_END) {
			selected_item = static_cast<int>(items.size()) - 1;
			continue;
		}
		if (ch == L'd' || ch == KEY_DC) {
			removeAt(static_cast<size_t>(selected_item));
			if (getItems().empty()) {
				return {};
			}
			continue;
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			return items[static_cast<size_t>(selected_item)];
		}
	}
}
