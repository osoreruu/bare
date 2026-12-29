#pragma once
#include <cstddef>
#include <functional>
#include <string>

struct NativeOptions {
	long connect_timeout_seconds = 10;
	long transfer_timeout_seconds = 30;
	long max_redirects = 5;
	std::string user_agent;
	bool allow_private_addresses = false;
	bool directory_listing = true;
	bool show_hidden_files = true;
	bool idle_timeout = false;
	size_t max_response_bytes = size_t{32} * 1024 * 1024;
};

struct NativeResult {
	bool ok = false;
	long status_code = 0;
	std::string content_type;
	std::string effective_url;
	std::string error;
	bool input_required = false;
	std::string input_prompt;
	bool input_sensitive = false;
};

using NativeBodySink = std::function<bool(const char *, size_t)>;

bool is_native_scheme(const std::string &scheme);
NativeResult native_fetch(const std::string &url, const NativeOptions &options,
                          const NativeBodySink &sink);
