#pragma once
#include "protocols.h"
#include <string>

struct Config {
	std::string path;
	std::string homepage;
	std::string download_dir;
	std::string user_agent = "BareBrowser/0.2 (contact@example.com)";
	int history_limit = 500;
	bool save_history = true;
	std::string http_version = "auto";
	int connect_timeout = 10;
	int transfer_timeout = 30;
	int max_response_mb = 32;
	int max_redirects = 5;
	bool allow_private_addresses = false;
	ProtocolSettings protocols;
	std::string theme = "default";
	bool underline_links = true;
	bool status_hints = true;
	int tab_width = 4;
	int page_width = 0;

	Config();
	bool save() const;
};

bool valid_theme(const std::string &theme);
