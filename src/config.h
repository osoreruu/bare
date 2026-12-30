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
	bool tor_enabled = false;
	std::string tor_proxy_host = "127.0.0.1";
	int tor_proxy_port = 9050;
	std::string tor_bridge_mode = "auto";
	std::string tor_manual_bridges;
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
