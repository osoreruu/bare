#pragma once
#include "protocols.h"
#include <string>

struct DownloadResult {
	bool ok = false;
	std::string path;
	std::string error;
};

struct DownloadOptions {
	long connect_timeout_seconds = 10;
	long low_speed_time_seconds = 30;
	long max_redirects = 5;
	std::string user_agent = "BareBrowser/0.3 (contact@example.com)";
	bool allow_private_addresses = false;
	bool tor_enabled = false;
	std::string tor_proxy_host = "127.0.0.1";
	int tor_proxy_port = 9050;
	ProtocolSettings protocols;
};

std::string suggested_filename(const std::string &url);
DownloadResult download_url(const std::string &url, const std::string &destination,
                            const std::string &http_version = "auto",
                            const DownloadOptions &options = {});
