#pragma once
#include "parser.h"
#include "tui_layout.h"
#include <string>

struct RenderOptions {
	bool underline_links = true;
	bool status_hints = true;
};

void tuiRenderPage(const Document &page, const tui_detail::Layout &layout, int top,
                   int selected, int link_count, const std::string &notice,
                   const std::string &url, bool hasColors,
                   const RenderOptions &options = {}, int leftOffset = 0);
