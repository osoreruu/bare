#pragma once
#include "protocols.h"
#include <curl/curl.h>
#include <string>

struct sockaddr;

struct PrivateNetworkGuard {
	bool allow_private_addresses = false;
	bool allow_loopback = false;
	bool blocked = false;
};

// Returns true only for globally routable IPv4/IPv6 addresses.
bool is_public_sockaddr(const struct sockaddr *address);
void apply_private_network_guard(CURL *curl, PrivateNetworkGuard *guard);

struct FetchResult {
	bool ok = false;
	long status_code = 0;
	std::string html;
	std::string content_type;
	std::string effective_url;
	std::string error;
	bool input_required = false;
	std::string input_prompt;
	bool input_sensitive = false;
};

bool valid_http_version(const std::string &version);
void apply_http_version(CURL *curl, const std::string &version);
void apply_http_protocols(CURL *curl,
                          const ProtocolSettings &protocols = ProtocolSettings{});

class HttpClient {
public:
	HttpClient();
	~HttpClient();

	HttpClient(const HttpClient &) = delete;
	HttpClient &operator=(const HttpClient &) = delete;

	FetchResult get(const std::string &url);
	FetchResult post(const std::string &url, const std::string &body,
	                 const std::string &content_type = "application/x-www-form-urlencoded");
	void setVersion(const std::string &version);
	void setUserAgent(const std::string &user_agent);
	void setMaxRedirects(long max_redirects);
	void setAllowPrivateAddresses(bool allow);
	void setProtocolSettings(const ProtocolSettings &protocols);
	void setTorProxy(bool enabled, const std::string &host, int port);
	void setTimeouts(long connect_timeout_seconds, long transfer_timeout_seconds);
	void setMaxResponseBytes(size_t bytes);

private:
	CURL *curl_ = nullptr;
	std::string version_ = "auto";
	std::string user_agent_ = "BareBrowser/0.2 (contact@example.com)";
	long max_redirects_ = 5;
	long connect_timeout_seconds_ = 10;
	long transfer_timeout_seconds_ = 30;
	bool allow_private_addresses_ = false;
	ProtocolSettings protocols_;
	size_t max_response_bytes_ = size_t{32} * 1024 * 1024;
	bool tor_enabled_ = false;
	std::string tor_proxy_host_ = "127.0.0.1";
	int tor_proxy_port_ = 9050;

	FetchResult perform(const std::string &url, const std::string *body,
	                    const std::string &content_type);
};
