#pragma once
#include <string>

std::string normalize_input_url(const std::string &input);
std::string resolve_url(const std::string &base, const std::string &href);
std::string url_scheme(const std::string &url);
std::string url_encode_component(const std::string &value, bool preserve_slash = false);
std::string url_decode(const std::string &value);

// Splits "https://site/page#section" into url and fragment ("section").
void split_fragment(const std::string &url, std::string &without_fragment, std::string &fragment);
