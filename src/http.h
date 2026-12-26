#pragma once
#include <curl/curl.h>
#include <string>

struct FetchResult {
	bool ok = false;
	std::string html;
	std::string effective_url;
	std::string error;
};

class HttpClient {
public:
	HttpClient();
	~HttpClient();

	HttpClient(const HttpClient &) = delete;
	HttpClient &operator=(const HttpClient &) = delete;

	FetchResult get(const std::string &url);
	FetchResult post(const std::string &url, const std::string &body);

private:
	CURL *curl_ = nullptr;

	FetchResult perform(const std::string &url, const std::string *body);
};
