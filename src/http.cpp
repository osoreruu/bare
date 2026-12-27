#include "http.h"
#include <string>

bool valid_http_version(const std::string &version) {
	return version == "auto" || version == "0.9" || version == "1.0" ||
	       version == "1.1" || version == "2" || version == "3";
}

void apply_http_version(CURL *curl, const std::string &version) {
	if (curl == nullptr) {
		return;
	}

#if LIBCURL_VERSION_NUM >= 0x074000
	curl_easy_setopt(curl, CURLOPT_HTTP09_ALLOWED,
	                 (version == "auto" || version == "0.9") ? 1L : 0L);
#endif

	long value = CURL_HTTP_VERSION_NONE;
	if (version == "0.9" || version == "1.0") {
		value = CURL_HTTP_VERSION_1_0;
	} else if (version == "1.1") {
		value = CURL_HTTP_VERSION_1_1;
	} else if (version == "2") {
		value = CURL_HTTP_VERSION_2_0;
	} else if (version == "3") {
#if LIBCURL_VERSION_NUM >= 0x074200
		value = CURL_HTTP_VERSION_3;
#else
		value = CURL_HTTP_VERSION_1_1;
#endif
	}
	curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, value);
}

static size_t write_callback(char *ptr, size_t size, size_t nmemb, void *user_data) {
	size_t total = size * nmemb;
	auto *buffer = static_cast<std::string *>(user_data);
	buffer->append(ptr, total);
	return total;
}

HttpClient::HttpClient() {
	curl_ = curl_easy_init();
}

HttpClient::~HttpClient() {
	if (curl_ != nullptr) {
		curl_easy_cleanup(curl_);
	}
}

void HttpClient::setVersion(const std::string &version) {
	version_ = valid_http_version(version) ? version : "auto";
}

FetchResult HttpClient::perform(const std::string &url, const std::string *body) {
	FetchResult result;
	if (curl_ == nullptr) {
		result.error = "failed to initialize curl";
		return result;
	}

	// curl_easy_reset сохраняет cookie-движок и соединения.
	curl_easy_reset(curl_);
	curl_easy_setopt(curl_, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl_, CURLOPT_USERAGENT, "BareBrowser/0.2 (contact@example.com)");
	curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl_, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl_, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl_, CURLOPT_COOKIEFILE, "");
	curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, write_callback);
	curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &result.html);
	apply_http_version(curl_, version_);

	if (body != nullptr) {
		curl_easy_setopt(curl_, CURLOPT_POST, 1L);
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDS, body->data());
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
	}

	CURLcode code = curl_easy_perform(curl_);
	if (code != CURLE_OK) {
		result.error = curl_easy_strerror(code);
	} else {
		result.ok = true;
		char *effective = nullptr;
		if (curl_easy_getinfo(curl_, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK &&
		    effective != nullptr) {
			result.effective_url = effective;
		}
	}
	return result;
}

FetchResult HttpClient::get(const std::string &url) {
	return perform(url, nullptr);
}

FetchResult HttpClient::post(const std::string &url, const std::string &body) {
	return perform(url, &body);
}
