#include "tor.h"
#include "config.h"
#include "file_io.h"
#include "resource.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <limits>
#include <netdb.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string trim(const std::string &value) {
	size_t start = 0;
	while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
		++start;
	}
	size_t end = value.size();
	while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
		--end;
	}
	return value.substr(start, end - start);
}

std::string lower(std::string value) {
	for (char &c : value) {
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	return value;
}

std::string strip_quotes(const std::string &value) {
	if (value.size() >= 2 &&
	    ((value.front() == '"' && value.back() == '"') ||
	     (value.front() == '\'' && value.back() == '\''))) {
		return value.substr(1, value.size() - 2);
	}
	return value;
}

bool is_wildcard_host(const std::string &host) {
	std::string value = lower(trim(host));
	if (!value.empty() && value.front() == '[' && value.back() == ']') {
		value = value.substr(1, value.size() - 2);
	}
	struct in_addr v4 {};
	if (::inet_pton(AF_INET, value.c_str(), &v4) == 1) {
		return v4.s_addr == 0;
	}
	struct in6_addr v6 {};
	if (::inet_pton(AF_INET6, value.c_str(), &v6) == 1) {
		for (unsigned char c : v6.s6_addr) {
			if (c != 0) {
				return false;
			}
		}
		return true;
	}
	return false;
}

bool valid_host(const std::string &host) {
	if (host.empty()) {
		return false;
	}
	for (unsigned char c : host) {
		if (!std::isalnum(c) && c != '.' && c != '-' && c != '_' && c != ':' &&
		    c != '[' && c != ']') {
			return false;
		}
	}
	return !is_wildcard_host(host);
}

bool is_local_host(const std::string &host) {
	std::string lowered = lower(trim(host));
	if (lowered == "localhost" || lowered == "::1" || lowered == "[::1]") {
		return true;
	}
	if (lowered.rfind("127.", 0) == 0 && lowered.size() > 4) {
		for (unsigned char c : lowered) {
			if (!std::isdigit(c) && c != '.') {
				return false;
			}
		}
		return true;
	}
	return false;
}

bool safe_path(const std::string &path) {
	if (path.empty()) {
		return false;
	}
	for (unsigned char c : path) {
		if (c < 0x20 || c == 0x7f) {
			return false;
		}
	}
	return true;
}

std::string quote_torrc(const std::string &value) {
	bool simple = !value.empty();
	for (unsigned char c : value) {
		if (std::isspace(c) || c == '"' || c == '\\' || c == '#' ||
		    c < 0x20 || c == 0x7f) {
			simple = false;
			break;
		}
	}
	if (simple) {
		return value;
	}
	std::string quoted = "\"";
	for (unsigned char c : value) {
		if (c == '"' || c == '\\') {
			quoted.push_back('\\');
		}
		quoted.push_back(static_cast<char>(c));
	}
	quoted.push_back('"');
	return quoted;
}

std::string find_in_path(const std::string &name) {
	if (name.find('/') != std::string::npos) {
		return ::access(name.c_str(), X_OK) == 0 ? name : std::string();
	}
	const char *path_env = std::getenv("PATH");
	std::string path = path_env != nullptr && *path_env != '\0'
		? path_env
		: "/usr/local/bin:/usr/bin:/bin";
	size_t start = 0;
	while (start <= path.size()) {
		size_t end = path.find(':', start);
		if (end == std::string::npos) {
			end = path.size();
		}
		std::string dir = path.substr(start, end - start);
		if (!dir.empty()) {
			std::string candidate = dir + "/" + name;
			if (::access(candidate.c_str(), X_OK) == 0) {
				return candidate;
			}
		}
		if (end == path.size()) {
			break;
		}
		start = end + 1;
	}
	return {};
}

int connect_tcp(const std::string &host, int port, int timeout_ms) {
	if (!valid_host(host) || port <= 0 || port > 65535) {
		return -1;
	}
	std::string connect_host = host;
	if (!connect_host.empty() && connect_host.front() == '[' &&
	    connect_host.back() == ']') {
		connect_host = connect_host.substr(1, connect_host.size() - 2);
	}
	if (connect_host == "0.0.0.0") {
		connect_host = "127.0.0.1";
	} else if (connect_host == "::") {
		connect_host = "::1";
	}
	struct addrinfo hints {};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *addresses = nullptr;
	std::string service = std::to_string(port);
	if (::getaddrinfo(connect_host.c_str(), service.c_str(), &hints, &addresses) != 0) {
		return -1;
	}
	AddrInfoGuard addresses_guard(addresses);
	int connected_fd = -1;
	for (struct addrinfo *address = addresses; address != nullptr && connected_fd < 0;
	     address = address->ai_next) {
		int fd = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
		if (fd < 0) {
			continue;
		}
		FdGuard fd_guard(fd);
		int flags = ::fcntl(fd, F_GETFL, 0);
		if (flags >= 0) {
			(void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
		}
		bool open = false;
		int result = ::connect(fd, address->ai_addr, address->ai_addrlen);
		if (result == 0) {
			open = true;
		} else if (errno == EINPROGRESS) {
			struct pollfd pfd{fd, POLLOUT, 0};
			if (::poll(&pfd, 1, timeout_ms) > 0) {
				int error = 0;
				socklen_t length = sizeof(error);
				if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
				    error == 0) {
					open = true;
				}
			}
		}
		if (open) {
			connected_fd = fd;
			fd_guard.release();
		}
	}
	return connected_fd;
}

bool proxy_port_open(const std::string &host, int port) {
	int fd = connect_tcp(host, port, 200);
	if (fd < 0) {
		return false;
	}
	FdGuard fd_guard(fd);
	return true;
}

bool socks5_proxy_ready(const std::string &host, int port) {
	int fd = connect_tcp(host, port, 500);
	if (fd < 0) {
		return false;
	}
	FdGuard fd_guard(fd);
	int flags = ::fcntl(fd, F_GETFL, 0);
	if (flags >= 0) {
		(void)::fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
	}
	struct timeval timeout{0, 500000};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	const unsigned char greeting[3] = {5, 1, 0};
	bool ok = false;
	if (::send(fd, greeting, sizeof(greeting), 0) == static_cast<ssize_t>(sizeof(greeting))) {
		unsigned char reply[2] = {0, 0};
		if (::recv(fd, reply, sizeof(reply), 0) == static_cast<ssize_t>(sizeof(reply))) {
			ok = reply[0] == 5 && reply[1] == 0;
		}
	}
	return ok;
}

std::streamoff log_size(const std::string &path) {
	std::error_code ec;
	auto size = std::filesystem::file_size(path, ec);
	return ec ? 0 : static_cast<std::streamoff>(size);
}

bool log_contains_since(const std::string &path, std::streamoff offset,
                        const std::string &needle) {
	std::ifstream input(path, std::ios::binary);
	if (!input) {
		return false;
	}
	input.seekg(0, std::ios::end);
	std::streamoff end = input.tellg();
	std::streamoff effective_offset = end < offset ? 0 : offset;
	if (end <= effective_offset) {
		return false;
	}
	std::streamoff start = std::max(effective_offset, end - 262144);
	input.seekg(start, std::ios::beg);
	std::string data((std::istreambuf_iterator<char>(input)),
	                 std::istreambuf_iterator<char>());
	return data.find(needle) != std::string::npos;
}

std::string log_tail(const std::string &path, size_t limit = 700) {
	std::ifstream input(path, std::ios::binary);
	if (!input) {
		return {};
	}
	input.seekg(0, std::ios::end);
	std::streamoff size = input.tellg();
	if (size <= 0) {
		return {};
	}
	std::streamoff start = std::max<std::streamoff>(0, size - static_cast<std::streamoff>(limit));
	input.seekg(start, std::ios::beg);
	std::string data((std::istreambuf_iterator<char>(input)),
	                 std::istreambuf_iterator<char>());
	std::string cleaned;
	for (unsigned char c : data) {
		if (c == '\n' || c == '\r' || c == '\t') {
			if (!cleaned.empty() && cleaned.back() != ' ') {
				cleaned.push_back(' ');
			}
		} else if (c >= 0x20 && c != 0x7f) {
			cleaned.push_back(static_cast<char>(c));
		}
	}
	return trim(cleaned);
}

bool file_contains_bridge(const std::string &path, std::string &bridges) {
	std::ifstream input(path, std::ios::binary);
	if (!input) {
		return false;
	}
	std::string raw((std::istreambuf_iterator<char>(input)),
	                std::istreambuf_iterator<char>());
	std::string error;
	std::string normalized = normalize_bridge_lines(raw, error);
	if (!error.empty()) {
		return false;
	}
	bridges = normalized;
	return true;
}

struct HttpBuffer {
	std::string data;
	bool too_large = false;
};

size_t moat_write(char *ptr, size_t size, size_t nmemb, void *user_data) {
	auto *buffer = static_cast<HttpBuffer *>(user_data);
	if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
		buffer->too_large = true;
		return 0;
	}
	size_t total = size * nmemb;
	if (buffer->data.size() + total > 1024 * 1024) {
		buffer->too_large = true;
		return 0;
	}
	buffer->data.append(ptr, total);
	return total;
}

std::vector<std::string> extract_json_strings(const std::string &json) {
	std::vector<std::string> values;
	for (size_t i = 0; i < json.size(); ++i) {
		if (json[i] != '"') {
			continue;
		}
		bool escaped = false;
		std::string value;
		size_t j = i + 1;
		for (; j < json.size(); ++j) {
			char c = json[j];
			if (escaped) {
				switch (c) {
				case 'n': value.push_back('\n'); break;
				case 'r': value.push_back('\r'); break;
				case 't': value.push_back('\t'); break;
				case '"': value.push_back('"'); break;
				case '\\': value.push_back('\\'); break;
				case '/': value.push_back('/'); break;
				default: value.push_back(c); break;
				}
				escaped = false;
			} else if (c == '\\') {
				escaped = true;
			} else if (c == '"') {
				values.push_back(value);
				i = j;
				break;
			} else {
				value.push_back(c);
			}
		}
		if (j >= json.size()) {
			break;
		}
	}
	return values;
}

std::string moat_post(const char *url, const std::string &body, std::string &error) {
	CURL *curl = curl_easy_init();
	if (curl == nullptr) {
		error = "failed to initialize curl";
		return {};
	}
	HttpBuffer buffer;
	struct curl_slist *headers = nullptr;
	headers = curl_slist_append(headers, "Content-Type: application/json");
	if (headers == nullptr) {
		curl_easy_cleanup(curl);
		error = "out of memory";
		return {};
	}
	curl_easy_setopt(curl, CURLOPT_URL, url);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
	curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_USERAGENT,
	                 "BareBrowser/0.3 (contact@example.com)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, moat_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
	CURLcode code = curl_easy_perform(curl);
	long status = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	if (buffer.too_large) {
		error = "response too large";
		return {};
	}
	if (code != CURLE_OK) {
		error = curl_easy_strerror(code);
		return {};
	}
	if (status < 200 || status >= 300) {
		error = "HTTP " + std::to_string(status);
		return {};
	}
	return buffer.data;
}

std::string json_unescape_string(const std::string &value) {
	std::string result;
	for (size_t i = 0; i < value.size(); ++i) {
		char c = value[i];
		if (c != '\\' || i + 1 >= value.size()) {
			result.push_back(c);
			continue;
		}
		char next = value[++i];
		switch (next) {
		case 'n': result.push_back('\n'); break;
		case 'r': result.push_back('\r'); break;
		case 't': result.push_back('\t'); break;
		case '"': result.push_back('"'); break;
		case '\\': result.push_back('\\'); break;
		case '/': result.push_back('/'); break;
		default: result.push_back(next); break;
		}
	}
	return result;
}

bool json_field_string(const std::string &object, const std::string &key,
                       std::string &value) {
	std::string needle = "\"" + key + "\"";
	size_t pos = object.find(needle);
	if (pos == std::string::npos) {
		return false;
	}
	pos += needle.size();
	while (pos < object.size() && std::isspace(static_cast<unsigned char>(object[pos]))) {
		++pos;
	}
	if (pos >= object.size() || object[pos] != ':') {
		return false;
	}
	++pos;
	while (pos < object.size() && std::isspace(static_cast<unsigned char>(object[pos]))) {
		++pos;
	}
	if (pos >= object.size() || object[pos] != '"') {
		return false;
	}
	++pos;
	std::string raw;
	bool escaped = false;
	for (; pos < object.size(); ++pos) {
		char c = object[pos];
		if (escaped) {
			raw.push_back('\\');
			raw.push_back(c);
			escaped = false;
		} else if (c == '\\') {
			escaped = true;
		} else if (c == '"') {
			value = json_unescape_string(raw);
			return true;
		} else {
			raw.push_back(c);
		}
	}
	return false;
}

bool json_field_int(const std::string &object, const std::string &key, int &value) {
	std::string needle = "\"" + key + "\"";
	size_t pos = object.find(needle);
	if (pos == std::string::npos) {
		return false;
	}
	pos += needle.size();
	while (pos < object.size() && std::isspace(static_cast<unsigned char>(object[pos]))) {
		++pos;
	}
	if (pos >= object.size() || object[pos] != ':') {
		return false;
	}
	++pos;
	while (pos < object.size() && std::isspace(static_cast<unsigned char>(object[pos]))) {
		++pos;
	}
	if (pos < object.size() && object[pos] == '"') {
		std::string text;
		if (!json_field_string(object, key, text)) {
			return false;
		}
		try {
			size_t used = 0;
			int parsed = std::stoi(text, &used);
			if (used != text.size()) {
				return false;
			}
			value = parsed;
			return true;
		} catch (...) {
			return false;
		}
	}
	size_t end = pos;
	if (end < object.size() && (object[end] == '-' || object[end] == '+')) {
		++end;
	}
	while (end < object.size() &&
	       std::isdigit(static_cast<unsigned char>(object[end]))) {
		++end;
	}
	if (end == pos) {
		return false;
	}
	try {
		value = std::stoi(object.substr(pos, end - pos));
		return true;
	} catch (...) {
		return false;
	}
}

void collect_moat_bridge_object(const std::string &object,
                                std::vector<std::string> &lines) {
	std::string type;
	std::string address;
	std::string fingerprint;
	std::string cert;
	int port = 0;
	if (!json_field_string(object, "type", type) || lower(type) != "obfs4" ||
	    !json_field_string(object, "address", address) ||
	    !json_field_string(object, "fingerprint", fingerprint) ||
	    !json_field_string(object, "cert", cert) ||
	    !json_field_int(object, "port", port)) {
		return;
	}
	if (port <= 0 || port > 65535 || address.find(':') != std::string::npos) {
		return;
	}
	if (cert.rfind("cert=", 0) == 0) {
		cert = cert.substr(5);
	}
	if (cert.empty()) {
		return;
	}
	std::string line = "Bridge obfs4 " + address + ":" + std::to_string(port) + " " +
		fingerprint + " cert=" + cert;
	int iat_mode = -1;
	if (json_field_int(object, "iat-mode", iat_mode) && iat_mode >= 0) {
		line += " iat-mode=" + std::to_string(iat_mode);
	}
	if (std::find(lines.begin(), lines.end(), line) == lines.end()) {
		lines.push_back(line);
	}
}

std::string fetch_auto_bridges(std::string &error) {
	const char *url = "https://bridges.torproject.org/moat/circumvention/request";
	const char *body =
		"{\"data\":[{\"version\":\"0.0.1\",\"type\":\"request\","
		"\"settings\":[{\"type\":\"transport\",\"value\":\"obfs4\"}]}]}";
	std::string request_error;
	std::string response = moat_post(url, body, request_error);
	if (!request_error.empty()) {
		error = request_error;
		return {};
	}
	return parse_moat_bridges(response, error);
}

} // namespace

std::string tor_install_hint_from_os_release(const std::string &content) {
	std::string id;
	std::string like;
	std::istringstream lines(content);
	std::string line;
	while (std::getline(lines, line)) {
		line = trim(line);
		if (line.rfind("ID=", 0) == 0) {
			id = lower(strip_quotes(trim(line.substr(3))));
		} else if (line.rfind("ID_LIKE=", 0) == 0) {
			like = lower(strip_quotes(trim(line.substr(8))));
		}
	}
	auto matches = [&](const char *name) {
		return id == name || like.find(name) != std::string::npos;
	};
	if (matches("arch") || matches("manjaro") || matches("endeavouros")) {
		return "sudo pacman -S tor obfs4proxy";
	}
	if (matches("debian") || matches("ubuntu") || matches("linuxmint") ||
	    matches("pop")) {
		return "sudo apt install tor obfs4proxy";
	}
	if (matches("fedora") || matches("rhel") || matches("centos")) {
		return "sudo dnf install tor obfs4proxy";
	}
	if (matches("suse") || matches("opensuse")) {
		return "sudo zypper install tor obfs4proxy";
	}
	if (matches("alpine")) {
		return "sudo apk add tor obfs4proxy";
	}
	if (matches("gentoo")) {
		return "sudo emerge net-vpn/tor net-proxy/obfs4proxy";
	}
	if (matches("void")) {
		return "sudo xbps-install -S tor obfs4proxy";
	}
	return "install tor and obfs4proxy with your distribution package manager";
}

std::string tor_install_hint() {
	std::ifstream input("/etc/os-release", std::ios::binary);
	std::string content((std::istreambuf_iterator<char>(input)),
	                    std::istreambuf_iterator<char>());
	if (content.empty()) {
		return tor_install_hint_from_os_release("");
	}
	return tor_install_hint_from_os_release(content);
}

std::string normalize_bridge_lines(const std::string &raw, std::string &error) {
	error.clear();
	std::vector<std::string> result;
	std::istringstream input(raw);
	std::string line;
	while (std::getline(input, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		line = trim(line);
		if (line.empty() || line[0] == '#') {
			continue;
		}
		for (unsigned char c : line) {
			if (c < 0x20 || c == 0x7f) {
				error = "bridge line contains control characters";
				return {};
			}
		}
		if (line.rfind("obfs4 ", 0) == 0) {
			line = "Bridge " + line;
		}
		if (line.rfind("Bridge obfs4 ", 0) != 0) {
			error = "bridge lines must start with 'Bridge obfs4 '";
			return {};
		}
		std::string rest = trim(line.substr(std::strlen("Bridge obfs4 ")));
		std::istringstream fields(rest);
		std::string address;
		std::string fingerprint;
		std::string cert;
		if (!(fields >> address >> fingerprint >> cert)) {
			error = "bridge line is missing address, fingerprint, or cert";
			return {};
		}
		size_t colon = address.rfind(':');
		if (colon == std::string::npos || colon == 0 || colon + 1 >= address.size()) {
			error = "bridge address must be host:port";
			return {};
		}
		size_t port = 0;
		for (size_t i = colon + 1; i < address.size(); ++i) {
			if (!std::isdigit(static_cast<unsigned char>(address[i]))) {
				error = "bridge port must be numeric";
				return {};
			}
			port = port * 10 + static_cast<size_t>(address[i] - '0');
			if (port > 65535) {
				break;
			}
		}
		if (port == 0 || port > 65535) {
			error = "bridge port is out of range";
			return {};
		}
		bool valid_fingerprint = fingerprint.size() == 40;
		for (unsigned char c : fingerprint) {
			if (!std::isxdigit(c)) {
				valid_fingerprint = false;
				break;
			}
		}
		if (!valid_fingerprint || cert.rfind("cert=", 0) != 0 || cert.size() <= 5) {
			error = "bridge line has an invalid fingerprint or cert";
			return {};
		}
		if (line.size() > 2048) {
			error = "bridge line is too long";
			return {};
		}
		result.push_back(line);
	}
	if (result.empty()) {
		error = "no obfs4 bridge lines found";
		return {};
	}
	std::string normalized;
	for (size_t i = 0; i < result.size(); ++i) {
		if (i != 0) {
			normalized.push_back('\n');
		}
		normalized += result[i];
	}
	return normalized;
}

std::string parse_moat_bridges(const std::string &response, std::string &error) {
	error.clear();
	std::vector<std::string> lines;
	auto add_bridge_text = [&](const std::string &value) {
		std::istringstream input(value);
		std::string line;
		while (std::getline(input, line)) {
			line = trim(line);
			if (line.rfind("obfs4 ", 0) == 0 ||
			    line.rfind("Bridge obfs4 ", 0) == 0) {
				if (std::find(lines.begin(), lines.end(), line) == lines.end()) {
					lines.push_back(line);
				}
			}
		}
	};
	for (const std::string &value : extract_json_strings(response)) {
		add_bridge_text(value);
	}
	std::vector<size_t> stack;
	bool in_string = false;
	bool escaped = false;
	for (size_t i = 0; i < response.size(); ++i) {
		char c = response[i];
		if (in_string) {
			if (escaped) {
				escaped = false;
			} else if (c == '\\') {
				escaped = true;
			} else if (c == '"') {
				in_string = false;
			}
			continue;
		}
		if (c == '"') {
			in_string = true;
		} else if (c == '{') {
			stack.push_back(i);
		} else if (c == '}' && !stack.empty()) {
			size_t start = stack.back();
			stack.pop_back();
			if (i - start <= 8192) {
				collect_moat_bridge_object(response.substr(start, i - start + 1), lines);
			}
		}
	}
	if (lines.empty()) {
		error = "no obfs4 bridges in response";
		return {};
	}
	std::string raw;
	for (const std::string &line : lines) {
		if (!raw.empty()) {
			raw.push_back('\n');
		}
		raw += line;
	}
	return normalize_bridge_lines(raw, error);
}

std::string generate_torrc(const Config &config, const std::string &bridge_lines,
                           const std::string &obfs4proxy_path,
                           const std::string &data_dir, const std::string &log_path,
                           std::string &error) {
	error.clear();
	std::string host = trim(config.tor_proxy_host);
	if (!valid_host(host)) {
		error = "invalid Tor proxy host";
		return {};
	}
	if (config.tor_proxy_port <= 0 || config.tor_proxy_port > 65535) {
		error = "invalid Tor proxy port";
		return {};
	}
	if (!is_local_host(host)) {
		error = "Tor listener host must be local when starting Tor";
		return {};
	}
	if (!safe_path(data_dir) || !safe_path(log_path)) {
		error = "invalid Tor data or log path";
		return {};
	}
	if (!bridge_lines.empty()) {
		std::string normalized = normalize_bridge_lines(bridge_lines, error);
		if (!error.empty()) {
			return {};
		}
		if (normalized != bridge_lines) {
			error = "bridge lines are not normalized";
			return {};
		}
		if (!safe_path(obfs4proxy_path) || obfs4proxy_path.empty()) {
			error = "obfs4proxy path is required when bridges are configured";
			return {};
		}
	}
	std::string listen_host = host;
	if (listen_host.find(':') != std::string::npos &&
	    !(listen_host.front() == '[' && listen_host.back() == ']')) {
		listen_host = "[" + listen_host + "]";
	}
	std::string torrc;
	torrc += "DataDirectory " + quote_torrc(data_dir) + "\n";
	torrc += "SocksPort " + listen_host + ":" +
		std::to_string(config.tor_proxy_port) + "\n";
	torrc += "Log notice file " + quote_torrc(log_path) + "\n";
	torrc += "RunAsDaemon 0\n";
	torrc += "ClientOnly 1\n";
	torrc += "AvoidDiskWrites 1\n";
	if (!bridge_lines.empty()) {
		torrc += "ClientTransportPlugin obfs4 exec " +
			quote_torrc(obfs4proxy_path) + "\n";
		torrc += "UseBridges 1\n";
		std::istringstream lines(bridge_lines);
		std::string line;
		while (std::getline(lines, line)) {
			if (!line.empty()) {
				torrc += line + "\n";
			}
		}
	} else {
		torrc += "UseBridges 0\n";
	}
	return torrc;
}

TorManager::TorManager() = default;

TorManager::~TorManager() {
	stop();
}

bool TorManager::running() const {
	return pid_ > 0;
}

pid_t TorManager::pid() const {
	return pid_;
}

void TorManager::stop() {
	if (pid_ <= 0) {
		return;
	}
	pid_t child = pid_;
	::kill(child, SIGTERM);
	auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
	int status = 0;
	while (std::chrono::steady_clock::now() < deadline) {
		pid_t result = ::waitpid(child, &status, WNOHANG);
		if (result == child || result < 0) {
			pid_ = -1;
			active_signature_.clear();
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(40));
	}
	::kill(child, SIGKILL);
	(void)::waitpid(child, &status, 0);
	pid_ = -1;
	active_signature_.clear();
}

TorStatus TorManager::ensureRunning(const Config &config) {
	TorStatus status;
	if (!config.tor_enabled) {
		status.ok = true;
		return status;
	}
	std::string proxy_host = trim(config.tor_proxy_host);
	if (!valid_host(proxy_host)) {
		status.error = "invalid Tor proxy host";
		return status;
	}
	if (config.tor_proxy_port <= 0 || config.tor_proxy_port > 65535) {
		status.error = "invalid Tor proxy port";
		return status;
	}

	std::string signature = proxy_host + ":" + std::to_string(config.tor_proxy_port) +
		"|" + config.tor_bridge_mode + "|" + config.tor_manual_bridges;
	if (pid_ > 0) {
		int child_status = 0;
		pid_t check = ::waitpid(pid_, &child_status, WNOHANG);
		if (check == pid_ || check < 0) {
			pid_ = -1;
			active_signature_.clear();
		} else if (active_signature_ == signature &&
		           proxy_port_open(proxy_host, config.tor_proxy_port)) {
			status.ok = true;
			status.reused = true;
			return status;
		} else {
			stop();
		}
	}
	if (pid_ <= 0 && proxy_port_open(proxy_host, config.tor_proxy_port)) {
		if (!socks5_proxy_ready(proxy_host, config.tor_proxy_port)) {
			status.error = "port " + std::to_string(config.tor_proxy_port) +
				" is open but is not a SOCKS5 proxy";
			return status;
		}
		status.ok = true;
		status.reused = true;
		return status;
	}
	if (!is_local_host(proxy_host)) {
		status.error = "Tor proxy host " + proxy_host +
			" is not reachable; start Tor there manually or use a local host";
		return status;
	}

	std::string tor_path = find_in_path("tor");
	if (tor_path.empty()) {
		status.error = "tor executable not found. Install with: " + tor_install_hint();
		return status;
	}
	std::filesystem::path tor_dir = std::filesystem::path(config.path).parent_path() / "tor";
	std::string torrc_path = (tor_dir / "torrc").string();
	std::string data_dir = (tor_dir / "data").string();
	std::string log_path = (tor_dir / "tor.log").string();
	std::string cache_path = (tor_dir / "auto-bridges").string();

	std::string bridges;
	std::string bridge_error;
	if (config.tor_bridge_mode == "off") {
		// Direct Tor connection without obfs4 bridges or obfs4proxy.
	} else if (config.tor_bridge_mode == "manual") {
		bridges = normalize_bridge_lines(config.tor_manual_bridges, bridge_error);
		if (!bridge_error.empty()) {
			status.error = "Tor manual bridges: " + bridge_error;
			return status;
		}
	} else {
		if (!file_contains_bridge(cache_path, bridges)) {
			std::string fetch_error;
			std::string fetched = fetch_auto_bridges(fetch_error);
			if (!fetched.empty()) {
				bridges = fetched;
				std::string write_error;
				if (!write_file_atomic(cache_path, bridges + "\n", &write_error)) {
					status.error = "failed to cache Tor bridges: " + write_error;
					return status;
				}
			} else if (!config.tor_manual_bridges.empty()) {
				std::string manual_error;
				std::string manual =
					normalize_bridge_lines(config.tor_manual_bridges, manual_error);
				if (manual_error.empty() && !manual.empty()) {
					bridges = std::move(manual);
				}
			}
			if (bridges.empty()) {
				status.error = "Tor auto bridge discovery failed: " + fetch_error +
					"; add Bridge obfs4 lines in Settings > Tor > Manual or in " +
					cache_path;
				return status;
			}
		}
	}

	std::string obfs4_path;
	if (!bridges.empty()) {
		obfs4_path = find_in_path("obfs4proxy");
		if (obfs4_path.empty()) {
			status.error = "obfs4proxy executable not found. Install with: " +
				tor_install_hint();
			return status;
		}
	}
	std::string torrc = generate_torrc(config, bridges, obfs4_path, data_dir, log_path,
	                                   bridge_error);
	if (!bridge_error.empty()) {
		status.error = "Tor configuration: " + bridge_error;
		return status;
	}
	std::error_code fs_error;
	std::filesystem::create_directories(data_dir, fs_error);
	if (fs_error) {
		status.error = "failed to create Tor data directory: " + fs_error.message();
		return status;
	}
	std::string write_error;
	if (!write_file_atomic(torrc_path, torrc, &write_error)) {
		status.error = "failed to write Tor configuration: " + write_error;
		return status;
	}
	std::streamoff log_offset = log_size(log_path);

	pid_t child = ::fork();
	if (child < 0) {
		status.error = std::string("failed to start Tor: ") + std::strerror(errno);
		return status;
	}
	if (child == 0) {
		(void)::setsid();
#ifdef __linux__
		(void)::prctl(PR_SET_PDEATHSIG, SIGTERM);
		if (::getppid() == 1) {
			::_exit(1);
		}
#endif
		int devnull = ::open("/dev/null", O_RDONLY);
		if (devnull >= 0) {
			(void)::dup2(devnull, STDIN_FILENO);
			if (devnull > STDERR_FILENO) {
				::close(devnull);
			}
		}
		int log_fd = ::open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
		if (log_fd >= 0) {
			(void)::dup2(log_fd, STDOUT_FILENO);
			(void)::dup2(log_fd, STDERR_FILENO);
			if (log_fd > STDERR_FILENO) {
				::close(log_fd);
			}
		}
		::execl(tor_path.c_str(), "tor", "-f", torrc_path.c_str(),
		       static_cast<char *>(nullptr));
		::_exit(127);
	}
	pid_ = child;
	active_signature_ = signature;
	active_log_path_ = log_path;

	auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	bool listener_open = false;
	while (std::chrono::steady_clock::now() < deadline) {
		int child_status = 0;
		pid_t check = ::waitpid(child, &child_status, WNOHANG);
		if (check == child || check < 0) {
			pid_ = -1;
			active_signature_.clear();
			std::string tail = log_tail(log_path);
			status.error = "Tor exited during startup";
			if (!tail.empty()) {
				status.error += ": " + tail;
			}
			return status;
		}
		if (!listener_open &&
		    proxy_port_open(proxy_host, config.tor_proxy_port)) {
			listener_open = true;
		}
		if (listener_open &&
		    log_contains_since(log_path, log_offset, "Bootstrapped 100%")) {
			status.ok = true;
			status.started = true;
			status.torrc_path = torrc_path;
			status.log_path = log_path;
			return status;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	stop();
	std::string tail = log_tail(log_path);
	if (!listener_open) {
		status.error = "Tor did not open SOCKS proxy " + proxy_host + ":" +
			std::to_string(config.tor_proxy_port) + " within 60 seconds";
	} else {
		status.error = "Tor did not finish bootstrapping within 60 seconds";
	}
	if (!tail.empty()) {
		status.error += ": " + tail;
	}
	return status;
}
