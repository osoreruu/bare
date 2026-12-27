#pragma once
#include <cstddef>
#include <string>

namespace tui_detail {

struct DecodedChar {
	wchar_t value = L'?';
	size_t length = 1;
};

DecodedChar decodeUtf8(const std::string &text, size_t pos);
int charWidth(wchar_t c);
std::string encodeUtf8(wchar_t c);
std::wstring fitText(const std::string &text, int width, bool mask);
int displayWidth(const std::string &text);
std::string truncateToWidth(const std::string &text, int max_width);
std::string tailToWidth(const std::string &text, int max_width, int &used_width);

} // namespace tui_detail
