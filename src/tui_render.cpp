#include "tui_render.h"
#include <ncurses.h>
#include <algorithm>
#include <string>

using namespace tui_detail;

void tuiRenderPage(const Document &page, const Layout &layout, int top, int selected,
                   int link_count, const std::string &notice, const std::string &url,
                   bool hasColors, const RenderOptions &options, int leftOffset) {
	erase();
	const int height = LINES;
	const int width = COLS;
	const int content_left = std::clamp(leftOffset, 0, width);
	const int content_width = std::max(0, width - content_left);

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
		while (idx < line.text.size() && col < content_width) {
			int link_id = line.link_ids[idx];
			int control_id = line.control_ids[idx];
			size_t end = idx;
			int segment_width = 0;
			while (end < line.text.size() &&
			       line.link_ids[end] == link_id &&
			       line.control_ids[end] == control_id) {
				int width_add = charWidth(line.text[end]);
				if (col + segment_width + width_add > content_width) {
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
			if (control_id >= 0 &&
			    static_cast<size_t>(control_id) < page.controls.size()) {
				const FormControl &control =
					page.controls[static_cast<size_t>(control_id)];
				if (selected == link_count + control_id) {
					attributes = hasColors ? A_BOLD : A_REVERSE;
					pair = 3;
				} else {
					pair = 5;
					if (control.type == ControlType::Submit ||
					    control.type == ControlType::Button) {
						attributes = A_BOLD;
					}
				}
			} else if (link_id >= 0 && static_cast<size_t>(link_id) < page.links.size()) {
				const std::string &href = page.links[static_cast<size_t>(link_id)].href;
				if (link_id == selected) {
					attributes = hasColors ? A_BOLD : A_REVERSE;
					pair = 3;
				} else if (!href.empty() && href[0] == '#') {
					attributes = options.underline_links ? A_UNDERLINE : A_NORMAL;
					pair = 2;
				} else {
					attributes = options.underline_links ? A_UNDERLINE : A_NORMAL;
					pair = 1;
				}
			}

			if (hasColors && pair != 0) {
				attron(COLOR_PAIR(pair));
			}
			attron(attributes);
			std::wstring segment = line.text.substr(idx, end - idx);
			mvaddnwstr(row, content_left + col, segment.c_str(),
			           static_cast<int>(segment.size()));
			attroff(attributes);
			if (hasColors && pair != 0) {
				attroff(COLOR_PAIR(pair));
			}
			col += segment_width;
			idx = end;
		}
	}

	move(height - 1, 0);
	clrtoeol();
	if (hasColors) {
		attron(COLOR_PAIR(6));
	} else {
		attron(A_REVERSE);
	}
	std::string status;
	if (!notice.empty()) {
		status = " " + notice + " | " + url;
	} else if (!options.status_hints) {
		status = " " + url;
	} else {
		status = " " + url +
		         " | Arrows scroll | Tab links/fields | Enter follow/edit | g URL | o settings | "
		         "d/D download | m bookmark | b bookmarks | h history | Backspace back | q quit";
	}
	std::string shown_status = truncateToWidth(status, std::max(0, width - 1));
	mvaddnstr(height - 1, 0, shown_status.c_str(), static_cast<int>(shown_status.size()));
	if (hasColors) {
		attroff(COLOR_PAIR(6));
	} else {
		attroff(A_REVERSE);
	}
	refresh();
}
