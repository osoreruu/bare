#include "url.h"
#include <algorithm>
#include <cctype>

static std::string trim(const std::string &value) {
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

static bool has_scheme(const std::string &url) {
	if (url.empty() || !std::isalpha(static_cast<unsigned char>(url[0]))) {
		return false;
	}
	for (size_t i = 1; i < url.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(url[i]);
		if (c == ':') {
			return true;
		}
		if (!std::isalnum(c) && c != '+' && c != '-' && c != '.') {
			return false;
		}
	}
	return false;
}

static std::string remove_fragment(const std::string &url) {
	size_t pos = url.find('#');
	return pos == std::string::npos ? url : url.substr(0, pos);
}

static void dropLastSegment(std::string &output) {
	size_t slash = output.rfind('/');
	if (slash == std::string::npos) {
		output.clear();
	} else {
		output.resize(slash);
	}
}

static std::string removeDotSegments(const std::string &path) {
	std::string input = path;
	std::string output;
	while (!input.empty()) {
		if (input.rfind("../", 0) == 0) {
			input.erase(0, 3);
		} else if (input.rfind("./", 0) == 0) {
			input.erase(0, 2);
		} else if (input.rfind("/./", 0) == 0) {
			input.replace(0, 3, "/");
		} else if (input == "/.") {
			input = "/";
		} else if (input.rfind("/../", 0) == 0) {
			input.replace(0, 4, "/");
			dropLastSegment(output);
		} else if (input == "/..") {
			input = "/";
			dropLastSegment(output);
		} else if (input == "." || input == "..") {
			input.clear();
		} else {
			size_t next = input.find('/', input[0] == '/' ? 1 : 0);
			if (next == std::string::npos) {
				output += input;
				input.clear();
			} else {
				output.append(input, 0, next);
				input.erase(0, next);
			}
		}
	}
	return output;
}

static bool split_origin(const std::string &url, std::string &origin, std::string &path_and_query) {
	size_t scheme_end = url.find("://");
	if (scheme_end == std::string::npos) {
		return false;
	}
	size_t authority_start = scheme_end + 3;
	size_t slash = url.find('/', authority_start);
	size_t query = url.find('?', authority_start);
	size_t end = std::min(slash, query);
	if (slash == std::string::npos && query != std::string::npos) {
		end = query;
	}
	if (end == std::string::npos) {
		origin = url;
		path_and_query = "";
	} else {
		origin = url.substr(0, end);
		path_and_query = url.substr(end);
	}
	return true;
}

static bool looks_like_host_port(const std::string &url) {
	if (url.find("://") != std::string::npos) {
		return false;
	}
	size_t colon = url.find(':');
	if (colon == std::string::npos || colon == 0) {
		return false;
	}
	for (size_t i = 0; i < colon; ++i) {
		unsigned char c = static_cast<unsigned char>(url[i]);
		if (!std::isalnum(c) && c != '.' && c != '-' && c != '_') {
			return false;
		}
	}
	size_t pos = colon + 1;
	if (pos >= url.size() || !std::isdigit(static_cast<unsigned char>(url[pos]))) {
		return false;
	}
	while (pos < url.size() && std::isdigit(static_cast<unsigned char>(url[pos]))) {
		++pos;
	}
	return pos == url.size() || url[pos] == '/' || url[pos] == '?' || url[pos] == '#';
}

std::string normalize_input_url(const std::string &input) {
	std::string url = trim(input);
	if (url.empty()) {
		return url;
	}
	if (!has_scheme(url)) {
		if (url.rfind("//", 0) == 0) {
			url = "https:" + url;
		} else {
			url = "https://" + url;
		}
	} else if (looks_like_host_port(url)) {
		url = "https://" + url;
	}
	return url;
}

void split_fragment(const std::string &url, std::string &without_fragment, std::string &fragment) {
	size_t pos = url.find('#');
	if (pos == std::string::npos) {
		without_fragment = url;
		fragment.clear();
		return;
	}
	without_fragment = url.substr(0, pos);
	fragment = url.substr(pos + 1);
}

std::string resolve_url(const std::string &base, const std::string &href) {
	std::string target = trim(href);
	if (target.empty()) {
		return remove_fragment(base);
	}
	if (target[0] == '#') {
		return remove_fragment(base) + target;
	}
	if (has_scheme(target)) {
		return target;
	}

	size_t base_scheme = base.find("://");
	if (base_scheme == std::string::npos) {
		return target;
	}

	if (target.rfind("//", 0) == 0) {
		return base.substr(0, base_scheme + 1) + target;
	}

	std::string clean_base = remove_fragment(base);
	std::string origin;
	std::string base_rest;
	if (!split_origin(clean_base, origin, base_rest)) {
		return target;
	}

	size_t base_query = base_rest.find('?');
	std::string base_path = base_query == std::string::npos
		? base_rest
		: base_rest.substr(0, base_query);

	std::string fragment;
	size_t target_hash = target.find('#');
	std::string target_without_fragment = target;
	if (target_hash != std::string::npos) {
		target_without_fragment = target.substr(0, target_hash);
		fragment = target.substr(target_hash);
	}

	size_t target_query = target_without_fragment.find('?');
	std::string target_path = target_query == std::string::npos
		? target_without_fragment
		: target_without_fragment.substr(0, target_query);
	std::string target_query_part = target_query == std::string::npos
		? ""
		: target_without_fragment.substr(target_query);

	if (target_path.empty()) {
		return origin + base_path + target_query_part + fragment;
	}
	if (target_path[0] == '/') {
		return origin + removeDotSegments(target_path) + target_query_part + fragment;
	}

	size_t slash = base_path.rfind('/');
	std::string directory = slash == std::string::npos ? "/" : base_path.substr(0, slash + 1);
	std::string resolved = removeDotSegments(directory + target_path);
	if (resolved.empty()) {
		resolved = "/";
	}

	return origin + resolved + target_query_part + fragment;
}

std::string url_scheme(const std::string &url) {
	size_t colon = url.find(':');
	if (colon == std::string::npos || colon == 0) {
		return {};
	}
	std::string scheme = url.substr(0, colon);
	for (char &c : scheme) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return scheme;
}

bool is_onion_url(const std::string &url) {
	size_t scheme_end = url.find("://");
	if (scheme_end == std::string::npos) {
		return false;
	}
	size_t start = scheme_end + 3;
	size_t end = url.find_first_of("/?#", start);
	std::string authority = url.substr(start, end == std::string::npos
	                                           ? std::string::npos
	                                           : end - start);
	size_t at = authority.rfind('@');
	if (at != std::string::npos) {
		authority = authority.substr(at + 1);
	}
	if (authority.empty() || authority.front() == '[') {
		return false;
	}
	size_t colon = authority.rfind(':');
	std::string host = colon == std::string::npos
		? authority
		: authority.substr(0, colon);
	for (char &c : host) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	if (!host.empty() && host.back() == '.') {
		host.pop_back();
	}
	static const std::string suffix = ".onion";
	if (host.size() <= suffix.size()) {
		return false;
	}
	if (host.compare(host.size() - suffix.size(), suffix.size(), suffix) != 0) {
		return false;
	}
	char before = host[host.size() - suffix.size() - 1];
	return before != '.';
}

std::string tor_url_to_http(const std::string &url) {
	size_t sep = url.find("://");
	if (sep == std::string::npos || url_scheme(url) != "tor") {
		return url;
	}
	return "http://" + url.substr(sep + 3);
}

std::string url_encode_component(const std::string &value, bool preserve_slash) {
	static const char hex[] = "0123456789ABCDEF";
	std::string result;
	result.reserve(value.size() * 3);
	for (unsigned char c : value) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' ||
		    (preserve_slash && c == '/')) {
			result.push_back(static_cast<char>(c));
		} else {
			result.push_back('%');
			result.push_back(hex[c >> 4]);
			result.push_back(hex[c & 0x0F]);
		}
	}
	return result;
}

static int hex_digit(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	return -1;
}

std::string url_decode(const std::string &value) {
	std::string result;
	result.reserve(value.size());
	for (size_t i = 0; i < value.size(); ++i) {
		if (value[i] == '%' && i + 2 < value.size()) {
			int high = hex_digit(value[i + 1]);
			int low = hex_digit(value[i + 2]);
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
