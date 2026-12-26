#pragma once
#include <string>

std::string normalize_input_url(const std::string &input);
std::string resolve_url(const std::string &base, const std::string &href);

// Splits "https://site/page#section" into url and fragment ("section").
void split_fragment(const std::string &url, std::string &without_fragment, std::string &fragment);
