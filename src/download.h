#pragma once
#include <string>

struct DownloadResult {
	bool ok = false;
	std::string path;
	std::string error;
};

struct DownloadOptions {
	long connect_timeout_seconds = 10;
	long low_speed_time_seconds = 30;
	bool allow_private_addresses = false;
};

std::string suggested_filename(const std::string &url);
DownloadResult download_url(const std::string &url, const std::string &destination,
                            const std::string &http_version = "auto",
                            const DownloadOptions &options = {});
