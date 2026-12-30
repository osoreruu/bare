#include "bookmarks.h"
#include "config.h"
#include "content.h"
#include "download.h"
#include "history.h"
#include "http.h"
#include "normalizer.h"
#include "parser.h"
#include "tui.h"
#include "tor.h"
#include "tui_input.h"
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

static std::string display_prompt(const std::string &prompt) {
	std::string shown;
	for (unsigned char c : prompt) {
		if (c >= 32 && c != 127 && shown.size() < 120) {
			shown.push_back(static_cast<char>(c));
		}
	}
	return shown;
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
	client.setTorProxy(config.tor_enabled, config.tor_proxy_host, config.tor_proxy_port);
	client.setProtocolSettings(config.protocols);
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
	TorManager tor_manager;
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
		if (config.tor_enabled) {
			std::string scheme = url_scheme(initial_url);
			if (scheme == "http" || scheme == "https" || scheme == "tor") {
				TorStatus tor_status = tor_manager.ensureRunning(config);
				if (!tor_status.ok) {
					fprintf(stderr, "Error: Tor: %s\n", tor_status.error.c_str());
					return 1;
				}
			}
		}
		FetchResult page = client.get(initial_url);
		if (page.input_required) {
			std::string prompt = display_prompt(page.input_prompt);
			fprintf(stderr, "Error: input required%s%s\n",
			        prompt.empty() ? "" : ": ", prompt.c_str());
			return 1;
		}
		if (!page.ok) {
			fprintf(stderr, "Error: %s\n", page.error.c_str());
			return 1;
		}
		std::string effective = page.effective_url.empty() ? initial_url : page.effective_url;
		ContentOptions content_options;
		content_options.directory_listing = config.protocols.directory_listing;
		Document doc = document_from_response(page.html, page.content_type, effective,
		                                      content_options);
		std::string out = normalizer(std::move(doc.text));
		fwrite(out.data(), 1, out.size(), stdout);
		fflush(stdout);
		return 0;
	}

	Tui tui;
	tui.applyTheme(config);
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
		if (config.tor_enabled) {
			std::string scheme = url_scheme(clean_url);
			if (scheme == "http" || scheme == "https" || scheme == "tor") {
				TorStatus tor_status = tor_manager.ensureRunning(config);
				if (!tor_status.ok) {
					current_url = target;
					fragment.clear();
					doc = error_document("Tor: " + tor_status.error);
					return;
				}
			}
		}

		FetchResult page;
		std::string request_url = clean_url;
		int input_rounds = 0;
		bool sensitive_input = false;
		while (true) {
			page = post_body != nullptr
				? client.post(request_url, *post_body, content_type)
				: client.get(request_url);
			if (!page.input_required) {
				break;
			}
			if (post_body != nullptr || input_rounds >= 2) {
				page.ok = false;
				page.input_required = false;
				if (page.error.empty()) {
					page.error = "input required";
				}
				break;
			}
			sensitive_input = sensitive_input || page.input_sensitive;
			std::string prompt = display_prompt(page.input_prompt);
			std::string label = page.input_sensitive
				? "Password: "
				: (prompt.empty() ? "Input: " : prompt + ": ");
			bool cancelled = false;
			std::string value = tuiPromptInput(label, "", &cancelled, page.input_sensitive, tui.colorsEnabled());
			if (cancelled) {
				page.ok = false;
				page.input_required = false;
				page.error = "input cancelled";
				break;
			}
			std::string base = page.effective_url.empty() ? request_url : page.effective_url;
			request_url = build_get_target(base, url_encode_component(value));
			++input_rounds;
		}
		if (!page.ok) {
			current_url = target;
			fragment.clear();
			doc = error_document(page.error);
			return;
		}

		std::string effective = page.effective_url.empty() ? clean_url : page.effective_url;
		if (sensitive_input) {
			effective = build_get_target(effective, "");
		}
		ContentOptions content_options;
		content_options.directory_listing = config.protocols.directory_listing;
		doc = document_from_response(page.html, page.content_type, effective,
		                             content_options);
		current_url = effective;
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
		if (!config.tor_enabled) {
			tor_manager.stop();
		}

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
			if (config.tor_enabled) {
				std::string scheme = url_scheme(target);
				if (scheme == "http" || scheme == "https" || scheme == "tor") {
					TorStatus tor_status = tor_manager.ensureRunning(config);
					if (!tor_status.ok) {
						tui.notify("Download failed: Tor: " + tor_status.error);
						continue;
					}
				}
			}
			DownloadOptions options;
			options.connect_timeout_seconds = config.connect_timeout;
			options.low_speed_time_seconds = config.transfer_timeout;
			options.max_redirects = config.max_redirects;
			options.user_agent = config.user_agent;
			options.allow_private_addresses = config.allow_private_addresses;
			options.tor_enabled = config.tor_enabled;
			options.tor_proxy_host = config.tor_proxy_host;
			options.tor_proxy_port = config.tor_proxy_port;
			options.protocols = config.protocols;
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
