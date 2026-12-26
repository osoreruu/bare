#include "bookmarks.h"
#include "config.h"
#include "download.h"
#include "entities.h"
#include "history.h"
#include "normalizer.h"
#include "parser.h"
#include "tui.h"
#include "url.h"
#include <curl/curl.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct FetchResult {
	bool ok = false;
	std::string html;
	std::string effective_url;
	std::string error;
};

static size_t write_callback(char *ptr, size_t size, size_t nmemb, void *user_data) {
	size_t total = size * nmemb;
	auto *buffer = static_cast<std::string *>(user_data);
	buffer->append(ptr, total);
	return total;
}

static FetchResult fetch_url(const std::string &url) {
	FetchResult result;
	CURL *curl = curl_easy_init();
	if (curl == nullptr) {
		result.error = "failed to initialize curl";
		return result;
	}

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "BareBrowser/0.2 (contact@example.com)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &result.html);

	CURLcode code = curl_easy_perform(curl);
	if (code != CURLE_OK) {
		result.error = curl_easy_strerror(code);
	} else {
		result.ok = true;
		char *effective = nullptr;
		if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective != nullptr) {
			result.effective_url = effective;
		}
	}

	curl_easy_cleanup(curl);
	return result;
}

static Document error_document(const std::string &message) {
	Document doc;
	doc.text = "Error: " + message + "\n";
	return doc;
}

static std::string ask_url() {
	char url[1024];
	printf("Write your url: \n");
	if (fgets(url, sizeof(url), stdin) == nullptr) {
		return {};
	}
	url[strcspn(url, "\n")] = '\0';
	return url;
}

int main(int argc, char **argv) {
	curl_global_init(CURL_GLOBAL_DEFAULT);
	bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
	std::string input = argc > 1 ? argv[1] : "";

	// Обычный вывод для пайпов и неинтерактивного запуска.
	if (!interactive) {
		if (input.empty()) {
			input = ask_url();
		}
		if (input.empty()) {
			curl_global_cleanup();
			return 1;
		}
		std::string initial_url = normalize_input_url(input);
		FetchResult page = fetch_url(initial_url);
		if (!page.ok) {
			fprintf(stderr, "Error: %s\n", page.error.c_str());
			curl_global_cleanup();
			return 1;
		}
		std::string out = parser(page.html.data(), page.html.size());
		out = normalizer(std::move(out));
		out = do_entities(std::move(out));
		fwrite(out.data(), 1, out.size(), stdout);
		fflush(stdout);
		curl_global_cleanup();
		return 0;
	}

	Config config;
	Tui tui;
	if (input.empty()) {
		input = tui.startScreen(config.homepage);
		if (input.empty()) {
			curl_global_cleanup();
			return 0;
		}
	}
	std::string initial_url = normalize_input_url(input);

	Bookmarks bookmarks;
	History history(static_cast<size_t>(config.history_limit));
	std::vector<std::string> back_stack;
	std::string current_url;
	std::string fragment;
	Document doc;

	auto load_page = [&](const std::string &target) {
		std::string clean_url;
		std::string new_fragment;
		split_fragment(target, clean_url, new_fragment);

		FetchResult page = fetch_url(clean_url);
		if (!page.ok) {
			current_url = target;
			fragment.clear();
			doc = error_document(page.error);
			return;
		}

		doc = parse_document(page.html.data(), page.html.size());
		current_url = page.effective_url.empty() ? clean_url : page.effective_url;
		fragment = new_fragment;
		history.add(current_url);
	};

	load_page(initial_url);

	while (true) {
		std::string display_url = current_url;
		TuiAction action = tui.show(doc, display_url, fragment, bookmarks, history, config);
		fragment.clear();

		if (action.type == TuiActionType::Quit) {
			break;
		}

		if (action.type == TuiActionType::Back) {
			if (back_stack.empty()) {
				continue;
			}
			std::string target = back_stack.back();
			back_stack.pop_back();
			load_page(target);
			continue;
		}

		if (action.type == TuiActionType::Download) {
			std::string target = action.is_address
				? action.target
				: resolve_url(current_url, action.target);
			DownloadResult download = download_url(target, action.filename);
			if (download.ok) {
				tui.notify("Saved to " + download.path);
			} else {
				tui.notify("Download failed: " + download.error);
			}
			continue;
		}

		if (action.type == TuiActionType::Open) {
			std::string target;
			if (action.is_address) {
				target = (!action.target.empty() && action.target[0] == '#')
					? resolve_url(current_url, action.target)
					: normalize_input_url(action.target);
			} else {
				target = resolve_url(current_url, action.target);
			}
			back_stack.push_back(current_url);
			load_page(target);
		}
	}

	curl_global_cleanup();
	return 0;
}
