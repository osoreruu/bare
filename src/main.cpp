#include "bookmarks.h"
#include "config.h"
#include "download.h"
#include "history.h"
#include "http.h"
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
	if (char *newline = std::strchr(url, '\n')) {
		*newline = '\0';
	}
	return url;
}

static void apply_client_config(HttpClient &client, const Config &config) {
	client.setVersion(config.http_version);
	client.setUserAgent(config.user_agent);
	client.setMaxRedirects(config.max_redirects);
	client.setAllowPrivateAddresses(config.allow_private_addresses);
	client.setTimeouts(config.connect_timeout, config.transfer_timeout);
	client.setMaxResponseBytes(
		static_cast<size_t>(config.max_response_mb) * 1024U * 1024U);
}

static std::string build_get_target(const std::string &url, const std::string &query) {
	std::string base = url;
	std::string fragment;
	size_t hash = base.find('#');
	if (hash != std::string::npos) {
		fragment = base.substr(hash);
		base.resize(hash);
	}
	size_t question = base.find('?');
	if (question != std::string::npos) {
		base.resize(question);
	}
	if (!query.empty()) {
		base.push_back('?');
		base += query;
	}
	base += fragment;
	return base;
}

static int run(int argc, char **argv) {
	bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
	std::string input = argc > 1 ? argv[1] : "";
	Config config;
	HttpClient client;
	apply_client_config(client, config);

	// Обычный вывод для пайпов и неинтерактивного запуска.
	if (!interactive) {
		if (input.empty()) {
			input = ask_url();
		}
		if (input.empty()) {
			return 1;
		}
		std::string initial_url = normalize_input_url(input);
		FetchResult page = client.get(initial_url);
		if (!page.ok) {
			fprintf(stderr, "Error: %s\n", page.error.c_str());
			return 1;
		}
		// Lexbor уже декодирует HTML-сущности на этапе парсинга.
		std::string out = parser(page.html.data(), page.html.size());
		out = normalizer(std::move(out));
		fwrite(out.data(), 1, out.size(), stdout);
		fflush(stdout);
		return 0;
	}

	Tui tui;
	tui.applyTheme(config.theme);
	if (input.empty()) {
		input = tui.startScreen(config.homepage);
		if (input.empty()) {
			return 0;
		}
	}
	std::string initial_url = normalize_input_url(input);

	Bookmarks bookmarks;
	History history(static_cast<size_t>(config.history_limit), config.save_history);
	std::vector<std::string> back_stack;
	std::string current_url;
	std::string fragment;
	Document doc;

	auto load_page = [&](const std::string &target, const std::string *post_body = nullptr,
	                     const std::string &content_type = {}) {
		apply_client_config(client, config);
		std::string clean_url;
		std::string new_fragment;
		split_fragment(target, clean_url, new_fragment);

		FetchResult page = post_body != nullptr
			? client.post(clean_url, *post_body, content_type)
			: client.get(clean_url);
		if (!page.ok) {
			current_url = target;
			fragment.clear();
			doc = error_document(page.error);
			return;
		}

		doc = parse_document(page.html.data(), page.html.size());
		current_url = page.effective_url.empty() ? clean_url : page.effective_url;
		fragment = new_fragment;
		if (!history.add(current_url) && !history.lastError().empty()) {
			tui.notify("History not saved: " + history.lastError());
		}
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
			DownloadOptions options;
			options.connect_timeout_seconds = config.connect_timeout;
			options.low_speed_time_seconds = config.transfer_timeout;
			options.max_redirects = config.max_redirects;
			options.user_agent = config.user_agent;
			options.allow_private_addresses = config.allow_private_addresses;
			DownloadResult download = download_url(target, action.filename,
			                                       config.http_version, options);
			if (download.ok) {
				tui.notify("Saved to " + download.path);
			} else {
				tui.notify("Download failed: " + download.error);
			}
			continue;
		}

		if (action.type == TuiActionType::Submit) {
			std::string target = action.target.empty()
				? current_url
				: resolve_url(current_url, action.target);
			back_stack.push_back(current_url);
			if (action.post) {
				load_page(target, &action.body, action.content_type);
			} else {
				load_page(build_get_target(target, action.body));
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

	return 0;
}

int main(int argc, char **argv) {
	curl_global_init(CURL_GLOBAL_DEFAULT);
	int code = run(argc, argv);
	curl_global_cleanup();
	return code;
}
