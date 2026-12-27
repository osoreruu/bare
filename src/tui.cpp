#include "tui.h"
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
		init_pair(1, COLOR_CYAN, -1);
		init_pair(2, COLOR_MAGENTA, -1);
		init_pair(3, COLOR_BLACK, COLOR_YELLOW);
		init_pair(4, COLOR_GREEN, -1);
		has_colors_ = true;
	}
}

Tui::~Tui() {
	endwin();
}

void Tui::notify(const std::string &message) {
	notice_ = message;
}
