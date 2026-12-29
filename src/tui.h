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
	Download,
	Submit
};

struct TuiAction {
	TuiActionType type = TuiActionType::Quit;
	std::string target;
	bool is_address = false;
	std::string filename;
	int form_index = -1;
	int control_index = -1;
	std::string body;
	std::string content_type;
	bool post = false;
};

class Tui {
public:
	Tui();
	~Tui();

	std::string startScreen(const std::string &initial = "");
	TuiAction show(Document &doc, const std::string &url, const std::string &fragment,
	               Bookmarks &bookmarks, History &history, Config &config);
	void notify(const std::string &message);
	void applyTheme(const std::string &theme);

private:
	bool configScreen(Config &config);

	bool color_capable_ = false;
	bool has_colors_ = false;
	std::string notice_;
};
