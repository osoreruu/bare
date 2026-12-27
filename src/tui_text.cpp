#include "tui_text.h"
#include <climits>
#include <cstdint>
#include <cwchar>
#include <vector>

namespace tui_detail {

DecodedChar decodeUtf8(const std::string &text, size_t pos) {
	unsigned char first = static_cast<unsigned char>(text[pos]);
	if (first < 0x80) {
		return {static_cast<wchar_t>(first), 1};
	}

	int extra = 0;
	uint32_t code = 0;
	if ((first & 0xE0) == 0xC0) {
		extra = 1;
		code = first & 0x1F;
	} else if ((first & 0xF0) == 0xE0) {
		extra = 2;
		code = first & 0x0F;
	} else if ((first & 0xF8) == 0xF0) {
		extra = 3;
		code = first & 0x07;
	} else {
		return {L'?', 1};
	}

	if (pos + static_cast<size_t>(extra) >= text.size()) {
		return {L'?', 1};
	}
	for (int i = 1; i <= extra; ++i) {
		unsigned char next = static_cast<unsigned char>(text[pos + static_cast<size_t>(i)]);
		if ((next & 0xC0) != 0x80) {
			return {L'?', 1};
		}
		code = (code << 6) | (next & 0x3F);
	}
	if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
		return {L'?', 1};
	}
	if ((extra == 1 && code < 0x80) ||
	    (extra == 2 && code < 0x800) ||
	    (extra == 3 && code < 0x10000)) {
		return {L'?', 1};
	}
	return {static_cast<wchar_t>(code), static_cast<size_t>(extra) + 1};
}

int charWidth(wchar_t c) {
	int width = wcwidth(c);
	return width < 0 ? 1 : width;
}

std::string encodeUtf8(wchar_t c) {
	uint32_t code = static_cast<uint32_t>(c);
	if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
		return "?";
	}
	std::string result;
	if (code < 0x80) {
		result.push_back(static_cast<char>(code));
	} else if (code < 0x800) {
		result.push_back(static_cast<char>(0xC0 | (code >> 6)));
		result.push_back(static_cast<char>(0x80 | (code & 0x3F)));
	} else if (code < 0x10000) {
		result.push_back(static_cast<char>(0xE0 | (code >> 12)));
		result.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | (code & 0x3F)));
	} else {
		result.push_back(static_cast<char>(0xF0 | (code >> 18)));
		result.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
		result.push_back(static_cast<char>(0x80 | (code & 0x3F)));
	}
	return result;
}

std::wstring fitText(const std::string &text, int width, bool mask) {
	std::wstring result;
	int used = 0;
	for (size_t pos = 0; pos < text.size() && used < width;) {
		DecodedChar decoded = decodeUtf8(text, pos);
		pos += decoded.length;
		if (mask) {
			result.push_back(L'*');
			++used;
			continue;
		}
		int w = charWidth(decoded.value);
		if (used + w > width) {
			break;
		}
		result.push_back(decoded.value);
		used += w;
	}
	while (used < width) {
		result.push_back(L' ');
		++used;
	}
	return result;
}


int displayWidth(const std::string &text) {
	int width = 0;
	for (size_t pos = 0; pos < text.size();) {
		DecodedChar decoded = decodeUtf8(text, pos);
		pos += decoded.length;
		width += charWidth(decoded.value);
	}
	return width;
}

static std::vector<wchar_t> visibleCharacters(const std::string &text) {
	std::vector<wchar_t> chars;
	for (size_t pos = 0; pos < text.size();) {
		DecodedChar decoded = decodeUtf8(text, pos);
		pos += decoded.length;
		wchar_t value = decoded.value;
		if (value < 0x20 || (value >= 0x7F && value <= 0x9F)) {
			value = L' ';
		}
		chars.push_back(value);
	}
	return chars;
}

std::string truncateToWidth(const std::string &text, int max_width) {
	if (max_width <= 0) {
		return {};
	}
	std::string result;
	int used = 0;
	for (wchar_t value : visibleCharacters(text)) {
		int width = charWidth(value);
		if (used + width > max_width) {
			break;
		}
		result += encodeUtf8(value);
		used += width;
	}
	return result;
}

std::string tailToWidth(const std::string &text, int max_width, int &used_width) {
	used_width = 0;
	if (max_width <= 0) {
		return {};
	}
	std::vector<wchar_t> chars = visibleCharacters(text);
	size_t start = chars.size();
	for (size_t i = chars.size(); i > 0; --i) {
		int width = charWidth(chars[i - 1]);
		if (used_width + width > max_width) {
			break;
		}
		used_width += width;
		--start;
	}
	std::string result;
	for (size_t i = start; i < chars.size(); ++i) {
		result += encodeUtf8(chars[i]);
	}
	return result;
}

} // namespace tui_detail
