#include "normalizer.h"
#include <string>
#include <algorithm>

std::string normalizer(std::string out) {
	std::erase(out, '\r');
	std::erase(out, '\t');

	std::string result;
	result.reserve(out.size());
	int new_lines = 0;

	for (char c : out) {
		if (c == '\n' && ++new_lines > 2) {
			continue;
		}
		if (c != '\n') {
			new_lines = 0;
		}
		result.push_back(c);
	}
	return result;
}
