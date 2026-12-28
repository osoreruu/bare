#pragma once
#include <string>

struct Config {
	std::string path;
	std::string homepage;
	std::string download_dir;
	int history_limit = 500;
	bool save_history = true;
	std::string http_version = "auto";

	Config();
	bool save() const;
};
