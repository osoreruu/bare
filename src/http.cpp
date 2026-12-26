#include "http.h"
#include <string>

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
