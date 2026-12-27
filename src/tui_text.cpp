#include "tui_text.h"
#include <climits>
#include <cstdint>
#include <cwchar>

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
	char buffer[MB_LEN_MAX] = {};
	std::mbstate_t state{};
	size_t len = std::wcrtomb(buffer, c, &state);
	if (len == static_cast<size_t>(-1)) {
		return {};
	}
	return std::string(buffer, len);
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

} // namespace tui_detail
