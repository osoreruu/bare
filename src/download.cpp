#include "download.h"
#include "http.h"
#include "native.h"
#include "url.h"
#include <curl/curl.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

struct WriteContext {
	FILE *file = nullptr;
	bool failed = false;
};

constexpr long default_connect_timeout_seconds = 10;
constexpr long default_low_speed_time_seconds = 30;
constexpr long default_max_redirects = 5;
constexpr const char *default_user_agent = "BareBrowser/0.2 (contact@example.com)";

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
	if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
		context->failed = true;
		return 0;
	}
	size_t total = size * nmemb;
	if (total == 0) {
		return 0;
	}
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
                            const std::string &http_version,
                            const DownloadOptions &options) {
	DownloadResult result;
	if (destination.empty()) {
		result.error = "empty file name";
		return result;
	}
	std::string request_url = url;
	std::string scheme = url_scheme(request_url);
	if (scheme == "tor") {
		if (!options.tor_enabled) {
			result.error = "Tor is disabled; enable Tor to open tor:// URLs";
			return result;
		}
		request_url = tor_url_to_http(request_url);
		scheme = "http";
	}
	if (!options.protocols.allows(scheme)) {
		result.error = "protocol disabled: " + scheme;
		return result;
	}
	bool onion = is_onion_url(request_url);
	if (onion && scheme != "http" && scheme != "https") {
		result.error = "Tor .onion URLs support only HTTP(S)";
		return result;
	}
	if (onion && !options.tor_enabled) {
		result.error = "Tor is disabled; enable Tor to open .onion URLs";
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

	std::string temporary_template =
		(target.parent_path() / (target.filename().string() + ".part.XXXXXX")).string();
	std::vector<char> temporary_buffer(temporary_template.begin(), temporary_template.end());
	temporary_buffer.push_back('\0');
	int fd = ::mkstemp(temporary_buffer.data());
	if (fd < 0) {
		result.error = std::strerror(errno);
		return result;
	}
	std::string temporary(temporary_buffer.data());
	mode_t mask = ::umask(0);
	::umask(mask);
	(void)::fchmod(fd, static_cast<mode_t>(0666 & ~mask));

	WriteContext context;
	context.file = ::fdopen(fd, "wb");
	if (context.file == nullptr) {
		int open_error = errno;
		::close(fd);
		std::remove(temporary.c_str());
		result.error = std::strerror(open_error);
		return result;
	}

	long connect_timeout = options.connect_timeout_seconds > 0
		? options.connect_timeout_seconds
		: default_connect_timeout_seconds;
	long low_speed_time = options.low_speed_time_seconds > 0
		? options.low_speed_time_seconds
		: default_low_speed_time_seconds;
	long max_redirects = options.max_redirects >= 0
		? options.max_redirects
		: default_max_redirects;
	std::string user_agent;
	for (char c : options.user_agent) {
		if (c != '\r' && c != '\n') {
			user_agent.push_back(c);
		}
	}
	if (user_agent.empty()) {
		user_agent = default_user_agent;
	}

	if (is_native_scheme(scheme)) {
		NativeOptions native_options;
		native_options.connect_timeout_seconds = connect_timeout;
		native_options.transfer_timeout_seconds = low_speed_time;
		native_options.max_redirects = max_redirects;
		native_options.user_agent = user_agent;
		native_options.allow_private_addresses = options.allow_private_addresses;
		native_options.directory_listing = false;
		native_options.show_hidden_files = options.protocols.show_hidden_files;
		native_options.idle_timeout = true;
		native_options.max_response_bytes = 0;
		bool write_failed = false;
		NativeResult native = native_fetch(
			request_url, native_options,
			[&](const char *data, size_t size) {
				if (size == 0) {
					return true;
				}
				if (std::fwrite(data, 1, size, context.file) != size) {
					write_failed = true;
					return false;
				}
				return true;
			});
		if (std::fclose(context.file) != 0) {
			context.failed = true;
		}
		if (!native.ok) {
			std::remove(temporary.c_str());
			result.error = native.error.empty() ? "download failed" : native.error;
			return result;
		}
		if (write_failed || context.failed) {
			std::remove(temporary.c_str());
			result.error = "write error";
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

	CURL *curl = curl_easy_init();
	if (curl == nullptr) {
		std::fclose(context.file);
		std::remove(temporary.c_str());
		result.error = "failed to initialize curl";
		return result;
	}

	bool via_tor = options.tor_enabled && (scheme == "http" || scheme == "https");
	if (via_tor) {
		std::string proxy_host;
		for (unsigned char c : options.tor_proxy_host) {
			if (c >= 0x21 && c != 0x7f) {
				proxy_host.push_back(static_cast<char>(c));
			}
		}
		if (proxy_host.empty()) {
			proxy_host = "127.0.0.1";
		}
		int proxy_port = options.tor_proxy_port > 0 && options.tor_proxy_port <= 65535
			? options.tor_proxy_port
			: 9050;
		std::string proxy = "socks5h://" + proxy_host + ":" +
			std::to_string(proxy_port);
		curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
		curl_easy_setopt(curl, CURLOPT_NOPROXY, "");
	}
	curl_easy_setopt(curl, CURLOPT_URL, request_url.c_str());
	curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
	if (max_redirects > 0) {
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl, CURLOPT_MAXREDIRS, max_redirects);
	} else {
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
	}
	curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, connect_timeout);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, low_speed_time);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToFile);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);
	apply_http_version(curl, http_version);
	apply_http_protocols(curl, options.protocols);
	PrivateNetworkGuard guard;
	guard.allow_private_addresses = options.allow_private_addresses;
	guard.allow_loopback = via_tor;
	apply_private_network_guard(curl, &guard);

	CURLcode code = curl_easy_perform(curl);
	long response_code = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
	int close_status = std::fclose(context.file);
	if (close_status != 0) {
		context.failed = true;
	}
	curl_easy_cleanup(curl);

	if (guard.blocked) {
		std::remove(temporary.c_str());
		result.error = "blocked non-public address";
		return result;
	}
	if (context.failed) {
		std::remove(temporary.c_str());
		result.error = "write error";
		return result;
	}
	if (code != CURLE_OK) {
		std::remove(temporary.c_str());
		result.error = response_code >= 400
			? "HTTP " + std::to_string(response_code)
			: curl_easy_strerror(code);
		return result;
	}
	if (response_code != 0 && (response_code < 200 || response_code >= 300)) {
		std::remove(temporary.c_str());
		result.error = "HTTP " + std::to_string(response_code);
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
