#pragma once
#include "parser.h"
#include <string>

class Bookmarks;
class History;
struct Config;

enum class TuiActionType {
	Quit,
	Open,
	Back,
	Download
};

struct TuiAction {
	TuiActionType type = TuiActionType::Quit;
	std::string target;
	bool is_address = false;
	std::string filename;
};

class Tui {
public:
	Tui();
	~Tui();

	std::string startScreen(const std::string &initial = "");
	TuiAction show(const Document &doc, const std::string &url, const std::string &fragment,
	               Bookmarks &bookmarks, History &history, const Config &config);
	void notify(const std::string &message);

private:
	bool has_colors_ = false;
	std::string notice_;
};
