#include "download.h"
#include "http.h"
#include <curl/curl.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

struct WriteContext {
	FILE *file = nullptr;
	bool failed = false;
};

int hexValue(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

std::string decodePercent(const std::string &value) {
	std::string result;
	result.reserve(value.size());
	for (size_t i = 0; i < value.size(); ++i) {
		if (value[i] == '%' && i + 2 < value.size()) {
			int high = hexValue(value[i + 1]);
			int low = hexValue(value[i + 2]);
			if (high >= 0 && low >= 0) {
				result.push_back(static_cast<char>((high << 4) | low));
				i += 2;
				continue;
			}
		}
		result.push_back(value[i]);
	}
	return result;
}

std::string expandHome(const std::string &path) {
	if (path.empty() || path[0] != '~') {
		return path;
	}
	const char *home = std::getenv("HOME");
	if (home == nullptr || *home == '\0') {
		return path;
	}
	if (path.size() == 1) {
		return home;
	}
	if (path[1] == '/') {
		return std::string(home) + path.substr(1);
	}
	return path;
}

size_t writeToFile(char *ptr, size_t size, size_t nmemb, void *user_data) {
	auto *context = static_cast<WriteContext *>(user_data);
	size_t total = size * nmemb;
	size_t written = std::fwrite(ptr, 1, total, context->file);
	if (written != total) {
		context->failed = true;
	}
	return written;
}

} // namespace

std::string suggested_filename(const std::string &url) {
	std::string clean = url;
	size_t fragment = clean.find('#');
	if (fragment != std::string::npos) {
		clean.resize(fragment);
	}
	size_t query = clean.find('?');
	if (query != std::string::npos) {
		clean.resize(query);
	}

	size_t scheme = clean.find("://");
	size_t search_from = scheme == std::string::npos ? 0 : scheme + 3;
	size_t slash = clean.find('/', search_from);
	std::string name;
	if (slash != std::string::npos) {
		size_t last_slash = clean.rfind('/');
		name = clean.substr(last_slash + 1);
	} else if (scheme == std::string::npos) {
		name = clean;
	}
	name = decodePercent(name);

	std::string safe;
	for (unsigned char c : name) {
		if (c < 32 || c == 127) {
			continue;
		}
		if (c == '/' || c == '\\') {
			safe.push_back('_');
		} else {
			safe.push_back(static_cast<char>(c));
		}
	}
	if (safe.empty() || safe == "." || safe == "..") {
		return "index.html";
	}
	return safe;
}

DownloadResult download_url(const std::string &url, const std::string &destination,
                            const std::string &http_version) {
	DownloadResult result;
	if (destination.empty()) {
		result.error = "empty file name";
		return result;
	}

	std::filesystem::path target(expandHome(destination));
	std::error_code fs_error;
	if (destination.back() == '/' ||
	    (std::filesystem::exists(target, fs_error) && std::filesystem::is_directory(target, fs_error))) {
		target /= suggested_filename(url);
	}

	if (target.has_parent_path()) {
		std::filesystem::create_directories(target.parent_path(), fs_error);
		if (fs_error) {
			result.error = fs_error.message();
			return result;
		}
	}

	std::filesystem::path temporary = target;
	temporary += ".part";

	WriteContext context;
	context.file = std::fopen(temporary.c_str(), "wb");
	if (context.file == nullptr) {
		result.error = std::strerror(errno);
		return result;
	}

	CURL *curl = curl_easy_init();
	if (curl == nullptr) {
		std::fclose(context.file);
		std::remove(temporary.c_str());
		result.error = "failed to initialize curl";
		return result;
	}

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "BareBrowser/0.2 (contact@example.com)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToFile);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);
	apply_http_version(curl, http_version);

	CURLcode code = curl_easy_perform(curl);
	std::fclose(context.file);
	curl_easy_cleanup(curl);

	if (context.failed) {
		std::remove(temporary.c_str());
		result.error = "write error";
		return result;
	}
	if (code != CURLE_OK) {
		std::remove(temporary.c_str());
		result.error = curl_easy_strerror(code);
		return result;
	}

	std::filesystem::rename(temporary, target, fs_error);
	if (fs_error) {
		std::remove(temporary.c_str());
		result.error = fs_error.message();
		return result;
	}

	result.ok = true;
	result.path = target.string();
	return result;
}
