#include "tui.h"
#include "config.h"
#include <ncurses.h>
#include <clocale>
#include <csignal>
#include <cstdlib>
#include <string>

namespace {

void restoreTerminal(int signal_number) {
	endwin();
	std::_Exit(128 + signal_number);
}

} // namespace

Tui::Tui() {
	std::setlocale(LC_ALL, "");
	initscr();
	std::signal(SIGINT, restoreTerminal);
	std::signal(SIGTERM, restoreTerminal);
	std::signal(SIGHUP, restoreTerminal);
	cbreak();
	noecho();
	keypad(stdscr, TRUE);
	curs_set(0);

	if (has_colors()) {
		start_color();
		use_default_colors();
		color_capable_ = true;
	}
	applyTheme("default");
}

Tui::~Tui() {
	endwin();
}

void Tui::notify(const std::string &message) {
	notice_ = message;
}

void Tui::applyTheme(const std::string &theme) {
	std::string chosen = valid_theme(theme) ? theme : "default";
	if (!color_capable_) {
		has_colors_ = false;
		return;
	}
	has_colors_ = chosen != "mono";
	if (!has_colors_) {
		return;
	}

	short link_fg = COLOR_CYAN;
	short fragment_fg = COLOR_MAGENTA;
	short selection_fg = COLOR_BLACK;
	short selection_bg = COLOR_YELLOW;
	short label_fg = COLOR_GREEN;
	if (chosen == "green") {
		link_fg = COLOR_GREEN;
		fragment_fg = COLOR_YELLOW;
		selection_fg = COLOR_BLACK;
		selection_bg = COLOR_GREEN;
		label_fg = COLOR_CYAN;
	} else if (chosen == "amber") {
		link_fg = COLOR_YELLOW;
		fragment_fg = COLOR_RED;
		selection_fg = COLOR_BLACK;
		selection_bg = COLOR_YELLOW;
		label_fg = COLOR_YELLOW;
	} else if (chosen == "ocean") {
		link_fg = COLOR_CYAN;
		fragment_fg = COLOR_BLUE;
		selection_fg = COLOR_WHITE;
		selection_bg = COLOR_BLUE;
		label_fg = COLOR_CYAN;
	}
	init_pair(1, link_fg, -1);
	init_pair(2, fragment_fg, -1);
	init_pair(3, selection_fg, selection_bg);
	init_pair(4, label_fg, -1);
}
