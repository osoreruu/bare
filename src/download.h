#pragma once
#include <string>

struct DownloadResult {
	bool ok = false;
	std::string path;
	std::string error;
};

std::string suggested_filename(const std::string &url);
DownloadResult download_url(const std::string &url, const std::string &destination,
                            const std::string &http_version = "auto");
