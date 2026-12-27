#pragma once
#include <curl/curl.h>
#include <string>

struct FetchResult {
	bool ok = false;
	std::string html;
	std::string effective_url;
	std::string error;
};

bool valid_http_version(const std::string &version);
void apply_http_version(CURL *curl, const std::string &version);
void apply_http_protocols(CURL *curl);

class HttpClient {
public:
	HttpClient();
	~HttpClient();

	HttpClient(const HttpClient &) = delete;
	HttpClient &operator=(const HttpClient &) = delete;

	FetchResult get(const std::string &url);
	FetchResult post(const std::string &url, const std::string &body);
	void setVersion(const std::string &version);

private:
	CURL *curl_ = nullptr;
	std::string version_ = "auto";

	FetchResult perform(const std::string &url, const std::string *body);
};
