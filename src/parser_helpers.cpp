#include "parser_helpers.h"
#include <lexbor/dom/interfaces/element.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>

namespace parser_detail {

bool oneOf(std::string_view tag, std::initializer_list<std::string_view> set) {
	return std::find(set.begin(), set.end(), tag) != set.end();
}

std::string lower(std::string_view value) {
	std::string result(value);
	for (char &c : result) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return result;
}

std::string stripControlChars(std::string_view value) {
	std::string result;
	result.reserve(value.size());
	for (size_t i = 0; i < value.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(value[i]);
		if (c < 0x20 || c == 0x7F) {
			continue;
		}
		// C1 control characters (U+0080..U+009F) encoded in UTF-8.
		if (c == 0xC2 && i + 1 < value.size()) {
			unsigned char next = static_cast<unsigned char>(value[i + 1]);
			if (next >= 0x80 && next <= 0x9F) {
				++i;
				continue;
			}
		}
		result.push_back(static_cast<char>(c));
	}
	return result;
}

std::string attribute(lxb_dom_node_t *node, const char *name) {
	size_t len = 0;
	const lxb_char_t *value = lxb_dom_element_get_attribute(
		lxb_dom_interface_element(node),
		reinterpret_cast<const lxb_char_t *>(name),
		std::strlen(name),
		&len);
	if (value == nullptr || len == 0) {
		return {};
	}
	return stripControlChars(std::string_view(reinterpret_cast<const char *>(value), len));
}

bool hasAttribute(lxb_dom_node_t *node, const char *name) {
	return lxb_dom_element_has_attribute(
		lxb_dom_interface_element(node),
		reinterpret_cast<const lxb_char_t *>(name),
		std::strlen(name));
}

bool isHidden(lxb_dom_node_t *node) {
	if (hasAttribute(node, "hidden") || lower(attribute(node, "aria-hidden")) == "true") {
		return true;
	}
	std::string style = lower(attribute(node, "style"));
	style.erase(std::remove_if(style.begin(), style.end(), [](unsigned char c) {
		return c == ' ' || c == '\t' || c == '\n' || c == '\r';
	}), style.end());
	return style.find("display:none") != std::string::npos ||
	       style.find("visibility:hidden") != std::string::npos;
}


std::string trim(std::string value) {
	size_t start = 0;
	while (start < value.size() &&
	       (std::isspace(static_cast<unsigned char>(value[start])))) {
		++start;
	}
	size_t end = value.size();
	while (end > start &&
	       (std::isspace(static_cast<unsigned char>(value[end - 1])))) {
		--end;
	}
	return value.substr(start, end - start);
}

std::string cleanText(const std::string &value) {
	std::string result;
	bool pending_space = false;
	std::string trimmed = trim(value);
	for (size_t i = 0; i < trimmed.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(trimmed[i]);
		if (std::isspace(c)) {
			pending_space = true;
			continue;
		}
		if (c < 0x20 || c == 0x7F) {
			continue;
		}
		if (c == 0xC2 && i + 1 < trimmed.size()) {
			unsigned char next = static_cast<unsigned char>(trimmed[i + 1]);
			if (next >= 0x80 && next <= 0x9F) {
				++i;
				continue;
			}
		}
		if (pending_space && !result.empty()) {
			result.push_back(' ');
		}
		pending_space = false;
		result.push_back(static_cast<char>(c));
	}
	return result;
}

std::string nodeName(lxb_dom_node_t *node) {
	size_t len = 0;
	const lxb_char_t *raw = lxb_dom_node_name(node, &len);
	if (raw == nullptr || len == 0) {
		return {};
	}
	return lower(std::string_view(reinterpret_cast<const char *>(raw), len));
}

std::string nodeText(lxb_dom_node_t *node) {
	size_t len = 0;
	const lxb_char_t *text = lxb_dom_node_text_content(node, &len);
	if (text == nullptr || len == 0) {
		return {};
	}
	return std::string(reinterpret_cast<const char *>(text), len);
}

int displayWidth(const std::string &value) {
	int width = 0;
	for (unsigned char c : value) {
		if ((c & 0xC0) != 0x80) {
			++width;
		}
	}
	return std::max(1, width);
}

int parseSize(const std::string &value, int fallback) {
	size_t pos = 0;
	while (pos < value.size() && std::isspace(static_cast<unsigned char>(value[pos]))) {
		++pos;
	}
	if (pos < value.size() && value[pos] == '+') {
		++pos;
	}
	if (pos >= value.size() || !std::isdigit(static_cast<unsigned char>(value[pos]))) {
		return fallback;
	}
	int result = 0;
	for (; pos < value.size() && std::isdigit(static_cast<unsigned char>(value[pos])); ++pos) {
		if (result > 1000000) {
			return fallback;
		}
		result = result * 10 + (value[pos] - '0');
	}
	return result > 1000000 ? fallback : result;
}


} // namespace parser_detail
