#include "tui.h"
#include "bookmarks.h"
#include "config.h"
#include "download.h"
#include "history.h"
#include <ncurses.h>
#include <algorithm>
#include <climits>
#include <clocale>
#include <cstdint>
#include <cwchar>
#include <functional>
#include <string>
#include <vector>

namespace {

struct VisualLine {
	std::wstring text;
	std::vector<int> link_ids;
};

struct Layout {
	std::vector<VisualLine> lines;
	std::vector<int> link_line;
	std::vector<size_t> line_starts;
};

struct DecodedChar {
	wchar_t value = L'?';
	size_t length = 1;
};

DecodedChar decodeUtf8(const std::string &text, size_t pos) {
	unsigned char first = static_cast<unsigned char>(text[pos]);
	if (first < 0x80) {
		return {static_cast<wchar_t>(first), 1};
	}

	int extra = 0;
	uint32_t code = 0;
	if ((first & 0xE0) == 0xC0) {
		extra = 1;
		code = first & 0x1F;
	} else if ((first & 0xF0) == 0xE0) {
		extra = 2;
		code = first & 0x0F;
	} else if ((first & 0xF8) == 0xF0) {
		extra = 3;
		code = first & 0x07;
	} else {
		return {L'?', 1};
	}

	if (pos + static_cast<size_t>(extra) >= text.size()) {
		return {L'?', 1};
	}
	for (int i = 1; i <= extra; ++i) {
		unsigned char next = static_cast<unsigned char>(text[pos + static_cast<size_t>(i)]);
		if ((next & 0xC0) != 0x80) {
			return {L'?', 1};
		}
		code = (code << 6) | (next & 0x3F);
	}
	return {static_cast<wchar_t>(code), static_cast<size_t>(extra) + 1};
}

int charWidth(wchar_t c) {
	int width = wcwidth(c);
	return width < 0 ? 1 : width;
}

std::string encodeUtf8(wchar_t c) {
	char buffer[MB_LEN_MAX] = {};
	std::mbstate_t state{};
	size_t len = std::wcrtomb(buffer, c, &state);
	if (len == static_cast<size_t>(-1)) {
		return {};
	}
	return std::string(buffer, len);
}

Layout buildLayout(const Document &doc, int screen_width) {
	Layout layout;
	layout.link_line.assign(doc.links.size(), -1);
	const int width = std::max(1, screen_width);

	std::vector<int> link_at(doc.text.size(), -1);
	for (size_t index = 0; index < doc.links.size(); ++index) {
		const Link &link = doc.links[index];
		size_t from = std::min(link.start, doc.text.size());
		size_t to = std::min(link.end, doc.text.size());
		for (size_t pos = from; pos < to; ++pos) {
			link_at[pos] = static_cast<int>(index);
		}
	}

	VisualLine current;
	size_t current_start = 0;
	int current_width = 0;

	auto flushLine = [&](size_t next_start) {
		layout.lines.push_back(current);
		layout.line_starts.push_back(current_start);
		current = VisualLine{};
		current_width = 0;
		current_start = next_start;
	};

	auto appendChar = [&](wchar_t c, int link_id, size_t byte_pos, int width_add) {
		if (current_width > 0 && current_width + width_add > width) {
			flushLine(byte_pos);
		}
		if (current.text.empty()) {
			current_start = byte_pos;
		}
		current.text.push_back(c);
		current.link_ids.push_back(link_id);
		current_width += width_add;
		if (link_id >= 0 && static_cast<size_t>(link_id) < layout.link_line.size()) {
			layout.link_line[static_cast<size_t>(link_id)] = static_cast<int>(layout.lines.size());
		}
	};

	for (size_t pos = 0; pos < doc.text.size();) {
		DecodedChar decoded = decodeUtf8(doc.text, pos);
		wchar_t c = decoded.value;
		int link_id = link_at[pos];

		if (c == L'\n') {
			flushLine(pos + decoded.length);
			pos += decoded.length;
			continue;
		}
		if (c == L'\r') {
			pos += decoded.length;
			continue;
		}
		if (c == L'\t') {
			int spaces = 4 - (current_width % 4);
			for (int i = 0; i < spaces; ++i) {
				appendChar(L' ', link_id, pos, 1);
			}
			pos += decoded.length;
			continue;
		}

		appendChar(c, link_id, pos, charWidth(c));
		pos += decoded.length;
	}

	if (!current.text.empty() || layout.lines.empty()) {
		flushLine(doc.text.size());
	}
	return layout;
}

} // namespace

Tui::Tui() {
	std::setlocale(LC_ALL, "");
	initscr();
	cbreak();
	noecho();
	keypad(stdscr, TRUE);
	curs_set(0);

	if (has_colors()) {
		start_color();
		use_default_colors();
		init_pair(1, COLOR_CYAN, -1);
		init_pair(2, COLOR_MAGENTA, -1);
		init_pair(3, COLOR_BLACK, COLOR_YELLOW);
		has_colors_ = true;
	}
}

Tui::~Tui() {
	endwin();
}

void Tui::notify(const std::string &message) {
	notice_ = message;
}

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

		int logo_y = std::max(1, height / 2 - 7);
		int logo_x = std::max(0, (width - logo_width) / 2);
		for (int row = 0; row < logo_height; ++row) {
			if (has_colors_) {
				attron(COLOR_PAIR(1));
			}
			attron(A_BOLD);
			mvaddnstr(logo_y + row, logo_x, logo[row], std::max(0, width - logo_x));
			attroff(A_BOLD);
			if (has_colors_) {
				attroff(COLOR_PAIR(1));
			}
		}

		const std::string subtitle = "terminal web browser";
		int subtitle_y = logo_y + logo_height + 1;
		int subtitle_x = std::max(0, (width - static_cast<int>(subtitle.size())) / 2);
		if (subtitle_y < height - 4) {
			attron(A_DIM);
			mvaddnstr(subtitle_y, subtitle_x, subtitle.c_str(), std::max(0, width - subtitle_x));
			attroff(A_DIM);
		}

		const std::string label = "URL > ";
		int field_width = std::min(std::max(20, width - 8), 64);
		int field_x = std::max(0, (width - field_width) / 2);
		int field_y = subtitle_y + 2;
		if (field_y >= height - 2) {
			field_y = std::max(0, height - 3);
		}

		attron(A_REVERSE);
		mvhline(field_y, field_x, ' ', field_width);
		mvaddnstr(field_y, field_x + 1, label.c_str(), std::max(0, field_width - 2));
		attroff(A_REVERSE);

		int input_width = std::max(1, field_width - static_cast<int>(label.size()) - 2);
		std::string visible = input;
		if (static_cast<int>(visible.size()) > input_width) {
			visible = visible.substr(visible.size() - static_cast<size_t>(input_width));
		}
		mvaddnstr(field_y, field_x + 1 + static_cast<int>(label.size()), visible.c_str(), input_width);
		move(field_y, std::min(width - 1,
			field_x + 1 + static_cast<int>(label.size()) + static_cast<int>(visible.size())));

		const std::string hint = "Enter - open   |   Esc - quit";
		int hint_x = std::max(0, (width - static_cast<int>(hint.size())) / 2);
		if (height >= 1) {
			attron(A_DIM);
			mvaddnstr(height - 1, hint_x, hint.c_str(), std::max(0, width - hint_x));
			attroff(A_DIM);
		}
		refresh();
	};

	while (true) {
		draw();
		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			continue;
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
		if (ch >= 32 && ch < 127) {
			input.push_back(static_cast<char>(ch));
		} else if (ch > 127 && ch != KEY_RESIZE) {
			input += encodeUtf8(static_cast<wchar_t>(ch));
		}
	}
}

TuiAction Tui::show(const Document &doc, const std::string &url, const std::string &fragment,
                    Bookmarks &bookmarks, History &history, const Config &config) {
	Layout layout = buildLayout(doc, COLS);
	int top = 0;
	int selected = -1;
	std::string notice = notice_;
	notice_.clear();

	std::vector<int> selectable;
	for (size_t i = 0; i < doc.links.size(); ++i) {
		if (layout.link_line[i] >= 0) {
			selectable.push_back(static_cast<int>(i));
		}
	}
	if (!selectable.empty()) {
		selected = selectable.front();
	}

	auto viewHeight = []() {
		return std::max(1, LINES - 1);
	};

	auto clampTop = [&]() {
		int max_top = std::max(0, static_cast<int>(layout.lines.size()) - viewHeight());
		top = std::min(std::max(0, top), max_top);
	};

	auto lineForAnchor = [&](const std::string &name) -> int {
		if (name.empty()) {
			return 0;
		}
		for (const Anchor &anchor : doc.anchors) {
			if (anchor.name != name) {
				continue;
			}
			int line = 0;
			for (size_t i = 0; i < layout.line_starts.size(); ++i) {
				if (layout.line_starts[i] <= anchor.position) {
					line = static_cast<int>(i);
				} else {
					break;
				}
			}
			return line;
		}
		return -1;
	};

	auto jumpToAnchor = [&](const std::string &name) -> bool {
		int line = lineForAnchor(name);
		if (line < 0) {
			return false;
		}
		top = line;
		clampTop();
		return true;
	};

	auto ensureSelectedVisible = [&]() {
		if (selected < 0 || static_cast<size_t>(selected) >= layout.link_line.size()) {
			return;
		}
		int line = layout.link_line[static_cast<size_t>(selected)];
		if (line < 0) {
			return;
		}
		if (line < top) {
			top = line;
		} else if (line >= top + viewHeight()) {
			top = line - viewHeight() + 1;
		}
		clampTop();
	};

	auto moveSelection = [&](int direction) {
		if (selectable.empty()) {
			return;
		}
		auto it = std::find(selectable.begin(), selectable.end(), selected);
		int pos = it == selectable.end() ? 0 : static_cast<int>(it - selectable.begin());
		pos = (pos + direction + static_cast<int>(selectable.size())) % static_cast<int>(selectable.size());
		selected = selectable[static_cast<size_t>(pos)];
		ensureSelectedVisible();
	};

	auto browseList = [&](const std::string &title,
	                      const std::function<const std::vector<std::string> &()> &getItems,
	                      const std::function<void(size_t)> &removeAt) -> std::string {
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
			mvaddnstr(0, 0, (" " + title + " ").c_str(), std::max(0, width - 1));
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
				if (has_colors_ && pair != 0) {
					attron(COLOR_PAIR(pair));
				}
				attron(attributes);
				mvaddnstr(row + 1, 0, items[static_cast<size_t>(index)].c_str(), std::max(0, width - 1));
				attroff(attributes);
				if (has_colors_ && pair != 0) {
					attroff(COLOR_PAIR(pair));
				}
			}

			move(height - 1, 0);
			clrtoeol();
			attron(A_REVERSE);
			mvaddnstr(height - 1, 0, " Enter open | d delete | Esc cancel ", std::max(0, width - 1));
			attroff(A_REVERSE);
			refresh();

			wint_t ch = 0;
			if (get_wch(&ch) == ERR) {
				continue;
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
	};

	auto promptInput = [&](const std::string &label, std::string buffer) -> std::string {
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
			if (ch >= 32 && ch < 127) {
				buffer.push_back(static_cast<char>(ch));
			} else if (ch > 127 && ch != KEY_RESIZE) {
				buffer += encodeUtf8(static_cast<wchar_t>(ch));
			}
		}
	};

	if (!fragment.empty()) {
		jumpToAnchor(fragment);
	}

	while (true) {
		clampTop();
		erase();

		const int height = LINES;
		const int width = COLS;

		for (int row = 0; row < height - 1; ++row) {
			int line_index = top + row;
			if (line_index >= static_cast<int>(layout.lines.size())) {
				break;
			}
			const VisualLine &line = layout.lines[static_cast<size_t>(line_index)];
			move(row, 0);
			clrtoeol();

			size_t idx = 0;
			int col = 0;
			while (idx < line.text.size() && col < width) {
				int link_id = line.link_ids[idx];
				size_t end = idx;
				int segment_width = 0;
				while (end < line.text.size() && line.link_ids[end] == link_id) {
					int width_add = charWidth(line.text[end]);
					if (col + segment_width + width_add > width) {
						break;
					}
					segment_width += width_add;
					++end;
				}
				if (end == idx) {
					break;
				}

				attr_t attributes = A_NORMAL;
				short pair = 0;
				if (link_id >= 0 && static_cast<size_t>(link_id) < doc.links.size()) {
					const std::string &href = doc.links[static_cast<size_t>(link_id)].href;
					if (link_id == selected) {
						attributes = A_BOLD;
						pair = 3;
					} else if (!href.empty() && href[0] == '#') {
						attributes = A_UNDERLINE;
						pair = 2;
					} else {
						attributes = A_UNDERLINE;
						pair = 1;
					}
				}

				if (has_colors_ && pair != 0) {
					attron(COLOR_PAIR(pair));
				}
				attron(attributes);
				std::wstring segment = line.text.substr(idx, end - idx);
				mvaddnwstr(row, col, segment.c_str(), static_cast<int>(segment.size()));
				attroff(attributes);
				if (has_colors_ && pair != 0) {
					attroff(COLOR_PAIR(pair));
				}
				col += segment_width;
				idx = end;
			}
		}

		move(height - 1, 0);
		clrtoeol();
		attron(A_REVERSE);
		std::string status;
		if (!notice.empty()) {
			status = " " + notice + " | " + url;
		} else {
			status = " " + url +
			         " | Arrows scroll | Tab/Left/Right links | Enter follow | g URL | "
			         "d/D download | m bookmark | b bookmarks | h history | Backspace back | q quit";
		}
		mvaddnstr(height - 1, 0, status.c_str(), std::max(0, width - 1));
		attroff(A_REVERSE);
		refresh();

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			continue;
		}
		notice.clear();

		if (ch == KEY_RESIZE) {
			layout = buildLayout(doc, COLS);
			clampTop();
			continue;
		}
		if (ch == KEY_UP) {
			top = std::max(0, top - 1);
			continue;
		}
		if (ch == KEY_DOWN) {
			++top;
			clampTop();
			continue;
		}
		if (ch == KEY_PPAGE) {
			top = std::max(0, top - viewHeight());
			continue;
		}
		if (ch == KEY_NPAGE) {
			top += viewHeight();
			clampTop();
			continue;
		}
		if (ch == KEY_HOME) {
			top = 0;
			continue;
		}
		if (ch == KEY_END || ch == L'G') {
			top = std::max(0, static_cast<int>(layout.lines.size()) - viewHeight());
			clampTop();
			continue;
		}
		if (ch == L'\t' || ch == KEY_RIGHT) {
			moveSelection(1);
			continue;
		}
		if (ch == KEY_BTAB || ch == KEY_LEFT) {
			moveSelection(-1);
			continue;
		}
		if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
			return {TuiActionType::Back, {}};
		}
		if (ch == L'q' || ch == L'Q') {
			return {TuiActionType::Quit, {}};
		}
		if (ch == L'm') {
			notice = bookmarks.add(url) ? "Bookmark added" : "Already bookmarked";
			continue;
		}
		if (ch == L'b') {
			if (bookmarks.items().empty()) {
				notice = "No bookmarks. Press m to add current page.";
				continue;
			}
			std::string target = browseList(
				"Bookmarks",
				[&]() -> const std::vector<std::string> & { return bookmarks.items(); },
				[&](size_t index) { bookmarks.remove(index); });
			if (!target.empty()) {
				return {TuiActionType::Open, target, true};
			}
			continue;
		}
		if (ch == L'h') {
			if (history.items().empty()) {
				notice = "History is empty.";
				continue;
			}
			std::string target = browseList(
				"History",
				[&]() -> const std::vector<std::string> & { return history.items(); },
				[&](size_t index) { history.remove(index); });
			if (!target.empty()) {
				return {TuiActionType::Open, target, true};
			}
			continue;
		}
		if (ch == L'g') {
			std::string target = promptInput("Go to URL: ", {});
			if (!target.empty()) {
				return {TuiActionType::Open, target, true};
			}
			continue;
		}
		if (ch == L'd' || ch == L'D') {
			std::string target = url;
			bool is_address = true;
			if (ch == L'd' && selected >= 0 && static_cast<size_t>(selected) < doc.links.size()) {
				const Link &link = doc.links[static_cast<size_t>(selected)];
				if (!link.href.empty() && link.href.rfind("javascript:", 0) != 0 &&
				    link.href[0] != '#') {
					target = link.href;
					is_address = false;
				}
			}
			std::string suggestion = suggested_filename(target);
			if (!config.download_dir.empty()) {
				suggestion = config.download_dir;
				if (suggestion.back() != '/') {
					suggestion.push_back('/');
				}
				suggestion += suggested_filename(target);
			}
			std::string filename = promptInput("Download to: ", suggestion);
			if (!filename.empty()) {
				return {TuiActionType::Download, target, is_address, filename};
			}
			continue;
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			if (selected < 0 || static_cast<size_t>(selected) >= doc.links.size()) {
				continue;
			}
			const Link &link = doc.links[static_cast<size_t>(selected)];
			if (link.href.empty() || link.href.rfind("javascript:", 0) == 0) {
				continue;
			}
			if (link.href[0] == '#') {
				jumpToAnchor(link.href.substr(1));
				continue;
			}
			return {TuiActionType::Open, link.href};
		}
	}
}
