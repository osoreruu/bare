#include "parser.h"
#include "normalizer.h"
#include <curl/curl.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstddef>

// Callback
static size_t callback(char *ptr, size_t size, size_t nmemb, void *htmldata) {
	size_t total_size = size * nmemb;
	auto *buffer = static_cast<std::string *>(htmldata);
	buffer->append(ptr, total_size);
	return total_size;
}

int main() {
	CURL *curl = curl_easy_init();
	CURLcode result;
	char url[1024];
	if (!curl) {
		fprintf(stderr, "Error: \n");
		return 1;
	}
	printf("Write your url: \n");
	fgets(url, sizeof(url), stdin);
	url[strcspn(url, "\n")] = '\0';
	// setopts for correct working
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "BareBrowser/0.1 (contact@example.com)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, callback);
	// curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	std::string html;
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &html);
	result = curl_easy_perform(curl);

	if (result != CURLE_OK) {
		fprintf(stderr, "Error: %s\n", curl_easy_strerror(result));
		curl_easy_cleanup(curl);
		return 1;
	}

	std::string text = normalizer(parser(html.data(), html.size()));
	fwrite(text.data(), 1, text.size(), stdout);
	fflush(stdout);
	curl_easy_cleanup(curl);
	return 0;
}