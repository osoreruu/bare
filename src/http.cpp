#include "http.h"
#include "native.h"
#include "url.h"
#include <cstdint>
#include <exception>
#include <limits>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>

namespace {

constexpr size_t default_max_response_bytes = size_t{32} * 1024 * 1024;
constexpr long default_connect_timeout_seconds = 10;
constexpr long default_transfer_timeout_seconds = 30;
constexpr long default_max_redirects = 5;
constexpr const char *default_user_agent = "BareBrowser/0.3 (contact@example.com)";

struct WriteContext {
	std::string *buffer = nullptr;
	size_t max_bytes = default_max_response_bytes;
	bool too_large = false;
	bool no_memory = false;
};

bool all_zero(const unsigned char *bytes, size_t count) {
	for (size_t i = 0; i < count; ++i) {
		if (bytes[i] != 0) {
			return false;
		}
	}
	return true;
}

bool is_public_ipv4_bytes(const unsigned char *b) {
	// b[0] is the most significant octet.
	if (b[0] == 0 || b[0] == 10 || b[0] == 127) {
		return false;
	}
	if (b[0] == 100 && b[1] >= 64 && b[1] <= 127) { // 100.64.0.0/10
		return false;
	}
	if (b[0] == 169 && b[1] == 254) { // link-local / cloud metadata
		return false;
	}
	if (b[0] == 172 && b[1] >= 16 && b[1] <= 31) {
		return false;
	}
	if (b[0] == 192 && b[1] == 0 && (b[2] == 0 || b[2] == 2)) {
		return false; // IETF protocol assignments / TEST-NET-1
	}
	if (b[0] == 192 && b[1] == 168) {
		return false;
	}
	if (b[0] == 198 && (b[1] == 18 || b[1] == 19)) { // benchmarking
		return false;
	}
	if (b[0] == 198 && b[1] == 51 && b[2] == 100) { // TEST-NET-2
		return false;
	}
	if (b[0] == 203 && b[1] == 0 && b[2] == 113) { // TEST-NET-3
		return false;
	}
	if (b[0] >= 224) { // multicast, reserved, broadcast
		return false;
	}
	return true;
}

bool is_public_ipv6(const struct in6_addr &addr) {
	const unsigned char *b = addr.s6_addr;

	// ::/96 (unspecified, loopback, deprecated IPv4-compatible).
	if (all_zero(b, 12)) {
		return false;
	}
	// ::ffff:0:0/96 (IPv4-mapped).
	if (all_zero(b, 10) && b[10] == 0xff && b[11] == 0xff) {
		return is_public_ipv4_bytes(b + 12);
	}
	// 64:ff9b::/96 (NAT64 well-known prefix).
	if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b &&
	    all_zero(b + 4, 8)) {
		return is_public_ipv4_bytes(b + 12);
	}
	// 64:ff9b:1::/48 (NAT64 local-use) and 100::/64 (discard-only).
	if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b &&
	    b[4] == 0x00 && b[5] == 0x01) {
		return false;
	}
	if (b[0] == 0x01 && b[1] == 0x00 && all_zero(b + 2, 6)) {
		return false;
	}
	// 2002::/16 (6to4) embeds an IPv4 address.
	if (b[0] == 0x20 && b[1] == 0x02) {
		return is_public_ipv4_bytes(b + 2);
	}
	// 2001:0000::/32 (Teredo), 2001:2::/48 (benchmarking),
	// 2001:10::/28 and 2001:20::/28 (ORCHID), 2001:db8::/32 (documentation),
	// and 3fff::/20 (documentation).
	if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00) {
		return false;
	}
	if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x02 &&
	    b[4] == 0x00 && b[5] == 0x00) {
		return false;
	}
	if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 &&
	    ((static_cast<unsigned>(b[3]) & 0xf0U) == 0x10U ||
	     (static_cast<unsigned>(b[3]) & 0xf0U) == 0x20U)) {
		return false;
	}
	if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8) {
		return false;
	}
	if (b[0] == 0x3f && b[1] == 0xff &&
	    (static_cast<unsigned>(b[2]) & 0xf0U) == 0x00U) {
		return false;
	}
	// Only global unicast 2000::/3 remains; this excludes fc00::/7 (unique
	// local), fe80::/10 (link-local), ff00::/8 (multicast), and unallocated
	// or special-purpose prefixes.
	return (static_cast<unsigned>(b[0]) & 0xe0U) == 0x20U;
}

bool is_loopback_sockaddr(const void *address) {
	if (address == nullptr) {
		return false;
	}
	const auto *sa = reinterpret_cast<const struct sockaddr *>(address);
	if (sa->sa_family == AF_INET) {
		const auto *in = reinterpret_cast<const struct sockaddr_in *>(sa);
		const auto *b = reinterpret_cast<const unsigned char *>(&in->sin_addr.s_addr);
		return b[0] == 127;
	}
	if (sa->sa_family == AF_INET6) {
		const auto *in6 = reinterpret_cast<const struct sockaddr_in6 *>(sa);
		const unsigned char *b = in6->sin6_addr.s6_addr;
		for (int i = 0; i < 15; ++i) {
			if (b[i] != 0) {
				return false;
			}
		}
		return b[15] == 1;
	}
	return false;
}

curl_socket_t open_socket_callback(void *clientp, curlsocktype purpose,
                                   struct curl_sockaddr *address) {
	(void)purpose;
	auto *guard = static_cast<PrivateNetworkGuard *>(clientp);
	if (address == nullptr) {
		if (guard != nullptr) {
			guard->blocked = true;
		}
		return CURL_SOCKET_BAD;
	}
	if (guard != nullptr && !guard->allow_private_addresses) {
		bool valid_length =
			(address->family == AF_INET &&
			 address->addrlen >= sizeof(struct sockaddr_in)) ||
			(address->family == AF_INET6 &&
			 address->addrlen >= sizeof(struct sockaddr_in6));
		if (!valid_length) {
			guard->blocked = true;
			return CURL_SOCKET_BAD;
		}
		if (guard->allow_loopback && is_loopback_sockaddr(&address->addr)) {
			return ::socket(address->family, address->socktype, address->protocol);
		}
		if (!is_public_sockaddr(&address->addr)) {
			guard->blocked = true;
			return CURL_SOCKET_BAD;
		}
	}
	return ::socket(address->family, address->socktype, address->protocol);
}

size_t write_callback(char *ptr, size_t size, size_t nmemb, void *user_data) {
	auto *context = static_cast<WriteContext *>(user_data);
	if (size != 0 && nmemb > std::numeric_limits<size_t>::max() / size) {
		context->too_large = true;
		return 0;
	}
	size_t total = size * nmemb;
	if (total > context->max_bytes ||
	    context->buffer->size() > context->max_bytes - total) {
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

bool is_public_sockaddr(const struct sockaddr *address) {
	if (address == nullptr) {
		return false;
	}
	if (address->sa_family == AF_INET) {
		const auto *in = reinterpret_cast<const struct sockaddr_in *>(address);
		return is_public_ipv4_bytes(
			reinterpret_cast<const unsigned char *>(&in->sin_addr.s_addr));
	}
	if (address->sa_family == AF_INET6) {
		const auto *in6 = reinterpret_cast<const struct sockaddr_in6 *>(address);
		return is_public_ipv6(in6->sin6_addr);
	}
	return false;
}

void apply_private_network_guard(CURL *curl, PrivateNetworkGuard *guard) {
	if (curl == nullptr) {
		return;
	}
	curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, open_socket_callback);
	curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, guard);
}

bool valid_http_version(const std::string &version) {
	return version == "auto" || version == "0.9" || version == "1.0" ||
	       version == "1.1" || version == "2" || version == "3";
}

void apply_http_protocols(CURL *curl, const ProtocolSettings &protocols) {
	if (curl == nullptr) {
		return;
	}
#if LIBCURL_VERSION_NUM >= 0x075500
	std::string allowed = "http,https";
	if (protocols.ftp) {
		allowed += ",ftp,ftps";
	}
	if (protocols.sftp) {
		allowed += ",sftp,scp";
	}
	if (protocols.gopher) {
		allowed += ",gopher,gophers";
	}
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, allowed.c_str());
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
	long allowed = CURLPROTO_HTTP | CURLPROTO_HTTPS;
	if (protocols.ftp) {
		allowed |= CURLPROTO_FTP | CURLPROTO_FTPS;
	}
	if (protocols.sftp) {
		allowed |= CURLPROTO_SFTP | CURLPROTO_SCP;
	}
	if (protocols.gopher) {
		allowed |= CURLPROTO_GOPHER;
#ifdef CURLPROTO_GOPHERS
		allowed |= CURLPROTO_GOPHERS;
#endif
	}
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS, allowed);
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

void HttpClient::setUserAgent(const std::string &user_agent) {
	std::string clean;
	for (char c : user_agent) {
		if (c != '\r' && c != '\n') {
			clean.push_back(c);
		}
	}
	user_agent_ = clean.empty() ? default_user_agent : clean;
}

void HttpClient::setMaxRedirects(long max_redirects) {
	max_redirects_ = max_redirects >= 0 ? max_redirects : default_max_redirects;
}

void HttpClient::setAllowPrivateAddresses(bool allow) {
	allow_private_addresses_ = allow;
}

void HttpClient::setProtocolSettings(const ProtocolSettings &protocols) {
	protocols_ = protocols;
}

void HttpClient::setTorProxy(bool enabled, const std::string &host, int port) {
	tor_enabled_ = enabled;
	std::string clean;
	for (unsigned char c : host) {
		if (c >= 0x21 && c != 0x7f) {
			clean.push_back(static_cast<char>(c));
		}
	}
	tor_proxy_host_ = clean.empty() ? "127.0.0.1" : clean;
	tor_proxy_port_ = port > 0 && port <= 65535 ? port : 9050;
}

void HttpClient::setTimeouts(long connect_timeout_seconds, long transfer_timeout_seconds) {
	if (connect_timeout_seconds > 0) {
		connect_timeout_seconds_ = connect_timeout_seconds;
	} else {
		connect_timeout_seconds_ = default_connect_timeout_seconds;
	}
	if (transfer_timeout_seconds > 0) {
		transfer_timeout_seconds_ = transfer_timeout_seconds;
	} else {
		transfer_timeout_seconds_ = default_transfer_timeout_seconds;
	}
}

void HttpClient::setMaxResponseBytes(size_t bytes) {
	max_response_bytes_ = bytes > 0 ? bytes : default_max_response_bytes;
}

FetchResult HttpClient::perform(const std::string &url, const std::string *body,
                                const std::string &content_type) {
	FetchResult result;
	std::string request_url = url;
	std::string scheme = url_scheme(request_url);
	if (scheme == "tor") {
		if (!tor_enabled_) {
			result.error = "Tor is disabled; enable Tor to open tor:// URLs";
			return result;
		}
		request_url = tor_url_to_http(request_url);
		scheme = "http";
	}
	if (!protocols_.allows(scheme)) {
		result.error = "protocol disabled: " + scheme;
		return result;
	}
	bool onion = is_onion_url(request_url);
	if (onion && scheme != "http" && scheme != "https") {
		result.error = "Tor .onion URLs support only HTTP(S)";
		return result;
	}
	if (onion && !tor_enabled_) {
		result.error = "Tor is disabled; enable Tor to open .onion URLs";
		return result;
	}
	if (is_native_scheme(scheme)) {
		if (body != nullptr) {
			result.error = "POST is not supported for " + scheme + " URLs";
			return result;
		}
		NativeOptions options;
		options.connect_timeout_seconds = connect_timeout_seconds_;
		options.transfer_timeout_seconds = transfer_timeout_seconds_;
		options.max_redirects = max_redirects_;
		options.user_agent = user_agent_;
		options.allow_private_addresses = allow_private_addresses_;
		options.directory_listing = protocols_.directory_listing;
		options.show_hidden_files = protocols_.show_hidden_files;
		options.max_response_bytes = max_response_bytes_;
		bool no_memory = false;
		NativeResult native = native_fetch(
			request_url, options,
			[&](const char *data, size_t size) {
				try {
					result.html.append(data, size);
					return true;
				} catch (...) {
					no_memory = true;
					return false;
				}
			});
		result.ok = native.ok;
		result.status_code = native.status_code;
		result.content_type = native.content_type;
		result.effective_url = native.effective_url;
		result.error = native.error;
		result.input_required = native.input_required;
		result.input_prompt = native.input_prompt;
		result.input_sensitive = native.input_sensitive;
		if (!result.ok && no_memory) {
			result.error = "out of memory";
		}
		return result;
	}
	if (body != nullptr && scheme != "http" && scheme != "https") {
		result.error = "POST is not supported for " + scheme + " URLs";
		return result;
	}
	if (curl_ == nullptr) {
		result.error = "failed to initialize curl";
		return result;
	}

	// curl_easy_reset сохраняет cookie-движок и соединения.
	curl_easy_reset(curl_);
	bool via_tor = tor_enabled_ && (scheme == "http" || scheme == "https");
	if (via_tor) {
		std::string proxy = "socks5h://" + tor_proxy_host_ + ":" +
			std::to_string(tor_proxy_port_);
		curl_easy_setopt(curl_, CURLOPT_PROXY, proxy.c_str());
		curl_easy_setopt(curl_, CURLOPT_NOPROXY, "");
	}
	curl_easy_setopt(curl_, CURLOPT_URL, request_url.c_str());
	curl_easy_setopt(curl_, CURLOPT_USERAGENT, user_agent_.c_str());
	if (max_redirects_ > 0) {
		curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl_, CURLOPT_MAXREDIRS, max_redirects_);
	} else {
		curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 0L);
	}
	curl_easy_setopt(curl_, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl_, CURLOPT_COOKIEFILE, "");
	curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, connect_timeout_seconds_);
	curl_easy_setopt(curl_, CURLOPT_TIMEOUT, transfer_timeout_seconds_);
	WriteContext write;
	write.buffer = &result.html;
	write.max_bytes = max_response_bytes_;
	curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, write_callback);
	curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &write);
	apply_http_version(curl_, version_);
	apply_http_protocols(curl_, protocols_);
	PrivateNetworkGuard guard;
	guard.allow_private_addresses = allow_private_addresses_;
	guard.allow_loopback = via_tor;
	apply_private_network_guard(curl_, &guard);

	struct curl_slist *headers = nullptr;
	if (body != nullptr) {
		if (body->size() > static_cast<size_t>(std::numeric_limits<long>::max())) {
			result.error = "request body too large";
			return result;
		}
		std::string header = "Content-Type: " +
			(content_type.empty() ? std::string("application/x-www-form-urlencoded") : content_type);
		headers = curl_slist_append(headers, header.c_str());
		if (headers == nullptr) {
			result.error = "out of memory";
			return result;
		}
		curl_easy_setopt(curl_, CURLOPT_HTTPHEADER, headers);
		curl_easy_setopt(curl_, CURLOPT_POST, 1L);
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDS, body->data());
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
	}

	CURLcode code = curl_easy_perform(curl_);
	if (headers != nullptr) {
		curl_easy_setopt(curl_, CURLOPT_HTTPHEADER, nullptr);
		curl_slist_free_all(headers);
	}

	long response_code = 0;
	if (curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &response_code) == CURLE_OK) {
		result.status_code = response_code;
	} else {
		response_code = 0;
	}
	char *effective = nullptr;
	if (curl_easy_getinfo(curl_, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK &&
	    effective != nullptr) {
		result.effective_url = effective;
	}
	char *content_type_header = nullptr;
	if (curl_easy_getinfo(curl_, CURLINFO_CONTENT_TYPE, &content_type_header) == CURLE_OK &&
	    content_type_header != nullptr) {
		result.content_type = content_type_header;
	}

	if (guard.blocked) {
		result.error = "blocked non-public address";
	} else if (write.too_large) {
		result.error = "response too large";
	} else if (write.no_memory) {
		result.error = "out of memory";
	} else if (code != CURLE_OK) {
		result.error = curl_easy_strerror(code);
	} else if (response_code != 0 && (response_code < 200 || response_code >= 300)) {
		result.error = "HTTP " + std::to_string(response_code);
	} else {
		result.ok = true;
	}
	return result;
}

FetchResult HttpClient::get(const std::string &url) {
	return perform(url, nullptr, {});
}

FetchResult HttpClient::post(const std::string &url, const std::string &body,
                             const std::string &content_type) {
	return perform(url, &body, content_type);
}
