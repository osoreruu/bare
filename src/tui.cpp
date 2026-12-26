#include "tui.h"
#include <ncurses.h>
#include <clocale>
#include <string>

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
