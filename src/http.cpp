#include "http.h"
#include <exception>
#include <limits>
#include <string>

namespace {

constexpr size_t max_response_bytes = 32 * 1024 * 1024;
constexpr long connect_timeout_seconds = 10;
constexpr long transfer_timeout_seconds = 30;

struct WriteContext {
	std::string *buffer = nullptr;
	bool too_large = false;
	bool no_memory = false;
};

size_t write_callback(char *ptr, size_t size, size_t nmemb, void *user_data) {
	auto *context = static_cast<WriteContext *>(user_data);
	if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
		context->too_large = true;
		return 0;
	}
	size_t total = size * nmemb;
	if (total > max_response_bytes ||
	    context->buffer->size() > max_response_bytes - total) {
		context->too_large = true;
		return 0;
	}
	try {
		context->buffer->append(ptr, total);
	} catch (...) {
		context->no_memory = true;
		return 0;
	}
	return total;
}

} // namespace

bool valid_http_version(const std::string &version) {
	return version == "auto" || version == "0.9" || version == "1.0" ||
	       version == "1.1" || version == "2" || version == "3";
}

void apply_http_protocols(CURL *curl) {
	if (curl == nullptr) {
		return;
	}
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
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
	curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, connect_timeout_seconds);
	curl_easy_setopt(curl_, CURLOPT_TIMEOUT, transfer_timeout_seconds);
	WriteContext write;
	write.buffer = &result.html;
	curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, write_callback);
	curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &write);
	apply_http_version(curl_, version_);
	apply_http_protocols(curl_);

	if (body != nullptr) {
		if (body->size() > static_cast<size_t>(std::numeric_limits<long>::max())) {
			result.error = "request body too large";
			return result;
		}
		curl_easy_setopt(curl_, CURLOPT_POST, 1L);
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDS, body->data());
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
	}

	CURLcode code = curl_easy_perform(curl_);
	if (write.too_large) {
		result.error = "response too large";
	} else if (write.no_memory) {
		result.error = "out of memory";
	} else if (code != CURLE_OK) {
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
