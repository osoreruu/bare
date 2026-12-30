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
}

Tui::~Tui() {
	endwin();
}

void Tui::notify(const std::string &message) {
	notice_ = message;
}

void Tui::applyTheme(const Config &config) {
	std::string chosen = valid_theme(config.theme) ? config.theme : "default";
	show_logo_ = config.show_logo;
	if (!color_capable_) {
		has_colors_ = false;
		return;
	}
	has_colors_ = chosen != "mono";
	if (!has_colors_) {
		return;
	}

	struct ColorSpec {
		short c256;
		short c16;
	};
	struct Palette {
		ColorSpec link_fg;
		ColorSpec fragment_fg;
		ColorSpec selection_fg;
		ColorSpec selection_bg;
		ColorSpec accent_fg;
		ColorSpec control_fg;
		ColorSpec status_fg;
		ColorSpec status_bg;
	};
	auto spec = [](short c256, short c16) { return ColorSpec{c256, c16}; };
	auto named = [](short color) { return ColorSpec{color, color}; };
	static const struct {
		const char *name;
		Palette palette;
	} palettes[] = {
		{"default", {named(COLOR_CYAN), named(COLOR_MAGENTA), named(COLOR_BLACK),
		             named(COLOR_YELLOW), named(COLOR_GREEN), named(COLOR_CYAN),
		             named(COLOR_BLACK), named(COLOR_WHITE)}},
		{"green", {named(COLOR_GREEN), named(COLOR_YELLOW), named(COLOR_BLACK),
		           named(COLOR_GREEN), named(COLOR_CYAN), named(COLOR_GREEN),
		           named(COLOR_BLACK), named(COLOR_GREEN)}},
		{"amber", {named(COLOR_YELLOW), named(COLOR_RED), named(COLOR_BLACK),
		           named(COLOR_YELLOW), named(COLOR_YELLOW), named(COLOR_YELLOW),
		           named(COLOR_BLACK), named(COLOR_YELLOW)}},
		{"ocean", {named(COLOR_CYAN), named(COLOR_BLUE), named(COLOR_WHITE),
		           named(COLOR_BLUE), named(COLOR_CYAN), named(COLOR_CYAN),
		           named(COLOR_WHITE), named(COLOR_BLUE)}},
		{"nord", {spec(110, COLOR_CYAN), spec(141, COLOR_MAGENTA), spec(236, COLOR_BLACK),
		          spec(110, COLOR_CYAN), spec(179, COLOR_YELLOW), spec(109, COLOR_CYAN),
		          spec(236, COLOR_BLACK), spec(110, COLOR_CYAN)}},
		{"gruvbox", {spec(109, COLOR_CYAN), spec(175, COLOR_MAGENTA), spec(235, COLOR_BLACK),
		             spec(214, COLOR_YELLOW), spec(142, COLOR_GREEN), spec(108, COLOR_GREEN),
		             spec(235, COLOR_BLACK), spec(214, COLOR_YELLOW)}},
		{"solarized", {spec(37, COLOR_CYAN), spec(125, COLOR_MAGENTA), spec(230, COLOR_WHITE),
		               spec(33, COLOR_BLUE), spec(64, COLOR_GREEN), spec(33, COLOR_BLUE),
		               spec(230, COLOR_WHITE), spec(33, COLOR_BLUE)}},
		{"dracula", {spec(117, COLOR_CYAN), spec(212, COLOR_MAGENTA), spec(236, COLOR_BLACK),
		             spec(117, COLOR_CYAN), spec(84, COLOR_GREEN), spec(141, COLOR_MAGENTA),
		             spec(236, COLOR_BLACK), spec(117, COLOR_CYAN)}},
		{"rose-pine", {spec(111, COLOR_CYAN), spec(211, COLOR_MAGENTA), spec(235, COLOR_BLACK),
		               spec(189, COLOR_WHITE), spec(152, COLOR_CYAN), spec(156, COLOR_GREEN),
		               spec(235, COLOR_BLACK), spec(189, COLOR_WHITE)}},
		{"tokyo", {spec(111, COLOR_CYAN), spec(176, COLOR_MAGENTA), spec(235, COLOR_BLACK),
		           spec(111, COLOR_CYAN), spec(114, COLOR_GREEN), spec(117, COLOR_CYAN),
		           spec(235, COLOR_BLACK), spec(111, COLOR_CYAN)}},
		{"catppuccin", {spec(117, COLOR_CYAN), spec(212, COLOR_MAGENTA), spec(235, COLOR_BLACK),
		                spec(117, COLOR_CYAN), spec(150, COLOR_GREEN), spec(183, COLOR_MAGENTA),
		                spec(235, COLOR_BLACK), spec(189, COLOR_WHITE)}},
		{"matrix", {spec(46, COLOR_GREEN), spec(82, COLOR_YELLOW), spec(16, COLOR_BLACK),
		            spec(46, COLOR_GREEN), spec(40, COLOR_GREEN), spec(46, COLOR_GREEN),
		            spec(16, COLOR_BLACK), spec(46, COLOR_GREEN)}},
	};
	const Palette *base = &palettes[0].palette;
	for (const auto &entry : palettes) {
		if (chosen == entry.name) {
			base = &entry.palette;
			break;
		}
	}
	const int available = COLORS > 0 ? COLORS : 8;
	auto pick = [&](const ColorSpec &color) -> short {
		short value = available >= 256 && color.c256 >= 0 && color.c256 < available
			? color.c256 : color.c16;
		if (value < 0) {
			return -1;
		}
		if (value >= available) {
			value = static_cast<short>(value % available);
		}
		return value;
	};
	auto namedColor = [&](const std::string &name) -> short {
		static const struct {
			const char *name;
			short value;
		} colors[] = {
			{"black", COLOR_BLACK}, {"red", COLOR_RED}, {"green", COLOR_GREEN},
			{"yellow", COLOR_YELLOW}, {"blue", COLOR_BLUE}, {"magenta", COLOR_MAGENTA},
			{"cyan", COLOR_CYAN}, {"white", COLOR_WHITE},
			{"bright_black", 8}, {"bright_red", 9}, {"bright_green", 10},
			{"bright_yellow", 11}, {"bright_blue", 12}, {"bright_magenta", 13},
			{"bright_cyan", 14}, {"bright_white", 15},
		};
		for (const auto &entry : colors) {
			if (name == entry.name) {
				short value = entry.value;
				if (available < 16 && value >= 8) {
					value = static_cast<short>(value - 8);
				}
				if (value >= available) {
					value = static_cast<short>(value % available);
				}
				return value;
			}
		}
		return -1;
	};
	short link_fg = pick(base->link_fg);
	short fragment_fg = pick(base->fragment_fg);
	short selection_fg = pick(base->selection_fg);
	short selection_bg = pick(base->selection_bg);
	short accent_fg = pick(base->accent_fg);
	short control_fg = pick(base->control_fg);
	short status_fg = pick(base->status_fg);
	short status_bg = pick(base->status_bg);
	auto overrideColor = [&](const std::string &value, short &target) {
		if (value.empty()) {
			return;
		}
		short parsed = namedColor(value);
		if (parsed >= 0) {
			target = parsed;
		}
	};
	overrideColor(config.link_color, link_fg);
	overrideColor(config.fragment_color, fragment_fg);
	overrideColor(config.control_color, control_fg);
	overrideColor(config.accent_color, accent_fg);
	overrideColor(config.selection_fg, selection_fg);
	overrideColor(config.selection_bg, selection_bg);
	overrideColor(config.status_fg, status_fg);
	overrideColor(config.status_bg, status_bg);

	init_pair(1, link_fg, -1);
	init_pair(2, fragment_fg, -1);
	init_pair(3, selection_fg, selection_bg);
	init_pair(4, accent_fg, -1);
	init_pair(5, control_fg, -1);
	init_pair(6, status_fg, status_bg);
}
