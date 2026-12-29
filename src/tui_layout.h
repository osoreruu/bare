#pragma once
#include "parser.h"
#include "tui_text.h"
#include <cstddef>
#include <string>
#include <vector>

namespace tui_detail {

struct VisualLine {
	std::wstring text;
	std::vector<int> link_ids;
	std::vector<int> control_ids;
};

struct Layout {
	std::vector<VisualLine> lines;
	std::vector<size_t> line_starts;
};

std::wstring formatControl(const Document &doc, int index);
Layout buildLayout(const Document &doc, int screen_width, int tab_width = 4);

} // namespace tui_detail
