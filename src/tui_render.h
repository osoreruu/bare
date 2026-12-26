#pragma once
#include "parser.h"
#include "tui_layout.h"
#include <string>

void tuiRenderPage(const Document &page, const tui_detail::Layout &layout, int top,
                   int selected, int link_count, const std::string &notice,
                   const std::string &url, bool hasColors);
