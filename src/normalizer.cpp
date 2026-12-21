#include "normalizer.h"
#include <string>
#include <algorithm>

std::string normalizer(std::string text) {
	std::erase(text, '\r');
	std::erase(text, '\0');
	std::erase(text, '\t');
	std::string out;
	int NewLine = 0;
	for (char c : text) {
		if (c == '\n' && ++NewLine > 2) continue;
		if (c != '\n') NewLine = 0;
		out += c;
	}
	return out;
}