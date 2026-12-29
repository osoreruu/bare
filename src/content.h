#pragma once
#include "parser.h"
#include <string>
#include <vector>

struct ListingEntry {
	std::string name;
	std::string href;
	bool directory = false;
	std::string detail;
};

struct ContentOptions {
	bool directory_listing = true;
};

std::string html_escape(const std::string &text);
std::string directory_listing_html(const std::string &title,
                                   const std::vector<ListingEntry> &entries);

// Converts raw response bytes into a renderable document according to the
// protocol/MIME type. HTML is parsed by Lexbor; text protocols are escaped and
// turned into preformatted documents with clickable links where applicable.
Document document_from_response(const std::string &body,
                                const std::string &content_type,
                                const std::string &url,
                                const ContentOptions &options = {});
