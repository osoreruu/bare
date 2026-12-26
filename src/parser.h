#pragma once
#include <cstddef>
#include <string>
#include <vector>

struct Link {
	size_t start = 0;
	size_t end = 0;
	std::string href;
};

struct Anchor {
	std::string name;
	size_t position = 0;
};

struct Document {
	std::string text;
	std::vector<Link> links;
	std::vector<Anchor> anchors;
};

Document parse_document(const char *raw_bytes, size_t html_len);
std::string parser(const char *raw_bytes, size_t html_len);
