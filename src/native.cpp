#include "native.h"
#include "content.h"
#include "http.h"
#include "resource.h"
#include "url.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#ifdef BARE_HAVE_SMB
#include <libsmbclient.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;

struct ParsedUrl {
	std::string scheme;
	std::string userinfo;
	std::string host;
	std::string port;
	std::string path;
	std::string query;
	std::string fragment;
};

std::string lowerAscii(std::string value) {
	for (char &c : value) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return value;
}

std::string trimWhitespace(const std::string &value) {
	size_t start = 0;
	while (start < value.size() &&
	       (value[start] == ' ' || value[start] == '\t' || value[start] == '\r')) {
		++start;
	}
	size_t end = value.size();
	while (end > start &&
	       (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r')) {
		--end;
	}
	return value.substr(start, end - start);
}

bool validScheme(const std::string &scheme) {
	if (scheme.empty() ||
	    (!(scheme[0] >= 'A' && scheme[0] <= 'Z') &&
	     !(scheme[0] >= 'a' && scheme[0] <= 'z'))) {
		return false;
	}
	for (char c : scheme) {
		if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
		    !(c >= '0' && c <= '9') && c != '+' && c != '-' && c != '.') {
			return false;
		}
	}
	return true;
}

bool validHostText(const std::string &host) {
	if (host.empty()) {
		return false;
	}
	for (unsigned char c : host) {
		if (c <= 0x20 || c == 0x7f || c == '/' || c == '?' || c == '#') {
			return false;
		}
	}
	return true;
}

bool parsePortText(const std::string &text, uint16_t &port) {
	if (text.empty() || text.size() > 5) {
		return false;
	}
	unsigned long value = 0;
	for (char c : text) {
		if (c < '0' || c > '9') {
			return false;
		}
		value = value * 10 + static_cast<unsigned long>(c - '0');
	}
	if (value == 0 || value > 65535) {
		return false;
	}
	port = static_cast<uint16_t>(value);
	return true;
}

bool parseUrl(const std::string &url, ParsedUrl &parsed, std::string &error) {
	parsed = ParsedUrl{};
	size_t scheme_end = url.find("://");
	if (scheme_end == std::string::npos) {
		error = "invalid URL";
		return false;
	}
	parsed.scheme = lowerAscii(url.substr(0, scheme_end));
	if (!validScheme(parsed.scheme)) {
		error = "invalid URL scheme";
		return false;
	}
	std::string rest = url.substr(scheme_end + 3);
	size_t hash = rest.find('#');
	if (hash != std::string::npos) {
		parsed.fragment = rest.substr(hash + 1);
		rest.resize(hash);
	}
	size_t authority_end = rest.find_first_of("/?");
	std::string authority = authority_end == std::string::npos
		? rest
		: rest.substr(0, authority_end);
	std::string tail = authority_end == std::string::npos
		? std::string()
		: rest.substr(authority_end);

	size_t at = authority.rfind('@');
	if (at != std::string::npos) {
		parsed.userinfo = authority.substr(0, at);
		authority = authority.substr(at + 1);
	}

	std::string hostport = authority;
	if (!hostport.empty() && hostport[0] == '[') {
		size_t close = hostport.find(']');
		if (close == std::string::npos) {
			error = "invalid IPv6 host";
			return false;
		}
		parsed.host = hostport.substr(1, close - 1);
		if (close + 1 < hostport.size()) {
			if (hostport[close + 1] != ':') {
				error = "invalid URL authority";
				return false;
			}
			parsed.port = hostport.substr(close + 2);
		}
		if (parsed.host.find(':') == std::string::npos) {
			error = "invalid IPv6 host";
			return false;
		}
	} else if (!hostport.empty()) {
		size_t colon = hostport.rfind(':');
		if (colon != std::string::npos &&
		    hostport.find(':') != colon) {
			error = "IPv6 host must be enclosed in brackets";
			return false;
		}
		if (colon != std::string::npos) {
			parsed.host = hostport.substr(0, colon);
			parsed.port = hostport.substr(colon + 1);
		} else {
			parsed.host = hostport;
		}
	}
	if (!parsed.host.empty() && !validHostText(parsed.host)) {
		error = "invalid URL host";
		return false;
	}
	if (!parsed.port.empty()) {
		uint16_t unused = 0;
		if (!parsePortText(parsed.port, unused)) {
			error = "invalid URL port";
			return false;
		}
	}

	if (!tail.empty() && tail[0] == '/') {
		size_t question = tail.find('?');
		if (question == std::string::npos) {
			parsed.path = tail;
		} else {
			parsed.path = tail.substr(0, question);
			parsed.query = tail.substr(question + 1);
		}
	} else if (!tail.empty()) {
		parsed.query = tail.substr(1);
	}
	return true;
}

bool hostIsIp(const std::string &host) {
	unsigned char buffer[sizeof(struct in6_addr)]{};
	return ::inet_pton(AF_INET, host.c_str(), buffer) == 1 ||
	       ::inet_pton(AF_INET6, host.c_str(), buffer) == 1;
}

std::string hostForAuthority(const ParsedUrl &parsed) {
	if (parsed.host.find(':') != std::string::npos) {
		return "[" + parsed.host + "]";
	}
	return parsed.host;
}

Deadline deadlineAfter(long seconds) {
	long bounded = std::max<long>(1, seconds);
	return Clock::now() + std::chrono::seconds(bounded);
}

int remainingMilliseconds(Deadline deadline) {
	auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
		deadline - Clock::now()).count();
	if (remaining <= 0) {
		return 0;
	}
	if (remaining > INT_MAX) {
		return INT_MAX;
	}
	return static_cast<int>(remaining);
}

bool waitForFd(int fd, short events, Deadline deadline) {
	while (true) {
		int timeout = remainingMilliseconds(deadline);
		if (timeout <= 0) {
			return false;
		}
		struct pollfd descriptor{};
		descriptor.fd = fd;
		descriptor.events = events;
		int ready = ::poll(&descriptor, 1, timeout);
		if (ready > 0) {
			return true;
		}
		if (ready == 0) {
			return false;
		}
		if (errno != EINTR) {
			return false;
		}
	}
}

bool connectHost(const std::string &host, const std::string &port,
                 const NativeOptions &options, int &fd, std::string &error) {
	struct addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;
	struct addrinfo *addresses = nullptr;
	int gai = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses);
	if (gai != 0) {
		error = std::string("host resolution failed: ") + ::gai_strerror(gai);
		return false;
	}
	if (addresses == nullptr) {
		error = "host resolution failed: no addresses";
		return false;
	}

	Deadline deadline = deadlineAfter(options.connect_timeout_seconds);
	bool sawBlocked = false;
	int last_error = 0;
	for (struct addrinfo *entry = addresses; entry != nullptr; entry = entry->ai_next) {
		if (!options.allow_private_addresses &&
		    !is_public_sockaddr(entry->ai_addr)) {
			sawBlocked = true;
			continue;
		}
		int candidate = ::socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
		if (candidate < 0) {
			last_error = errno;
			continue;
		}
		FdGuard candidate_guard(candidate);
		(void)::fcntl(candidate, F_SETFD, FD_CLOEXEC);
		int flags = ::fcntl(candidate, F_GETFL, 0);
		if (flags >= 0) {
			(void)::fcntl(candidate, F_SETFL, flags | O_NONBLOCK);
		}

		int result = ::connect(candidate, entry->ai_addr, entry->ai_addrlen);
		if (result < 0 && errno != EINPROGRESS && errno != EINTR) {
			last_error = errno;
			continue;
		}
		if (result < 0) {
			if (!waitForFd(candidate, POLLOUT, deadline)) {
				last_error = ETIMEDOUT;
				continue;
			}
			int socket_error = 0;
			socklen_t error_length = sizeof(socket_error);
			if (::getsockopt(candidate, SOL_SOCKET, SO_ERROR, &socket_error,
			                 &error_length) != 0) {
				socket_error = errno;
			}
			if (socket_error != 0) {
				last_error = socket_error;
				continue;
			}
		}
		::freeaddrinfo(addresses);
		fd = candidate;
		candidate_guard.release();
		return true;
	}
	::freeaddrinfo(addresses);

	if (last_error == ETIMEDOUT) {
		error = "connection timed out";
	} else if (last_error != 0) {
		error = std::string("connection failed: ") + std::strerror(last_error);
	} else if (sawBlocked) {
		error = "blocked non-public address";
	} else {
		error = "connection failed";
	}
	return false;
}

std::string lastOpenSslError(const char *prefix) {
	unsigned long code = ERR_get_error();
	if (code == 0) {
		return prefix;
	}
	char buffer[256];
	ERR_error_string_n(code, buffer, sizeof(buffer));
	return std::string(prefix) + ": " + buffer;
}

class Transport {
public:
	Transport() = default;
	Transport(const Transport &) = delete;
	Transport &operator=(const Transport &) = delete;
	~Transport() {
		close();
	}

	bool connect(const std::string &host, const std::string &port,
	             const NativeOptions &options, std::string &error) {
		close();
		if (!connectHost(host, port, options, fd_, error)) {
			return false;
		}
		transfer_timeout_seconds_ = options.transfer_timeout_seconds;
		return true;
	}

	bool startTls(const std::string &host, std::string &error) {
		ERR_clear_error();
		ctx_ = SSL_CTX_new(TLS_client_method());
		if (ctx_ == nullptr) {
			error = lastOpenSslError("TLS initialization failed");
			return false;
		}
		SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER, nullptr);
#ifdef TLS1_2_VERSION
		SSL_CTX_set_min_proto_version(ctx_, TLS1_2_VERSION);
#endif
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF
		SSL_CTX_set_options(ctx_, SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif
		if (SSL_CTX_set_default_verify_paths(ctx_) != 1) {
			error = lastOpenSslError("TLS trust store failed");
			return false;
		}
		X509_VERIFY_PARAM *param = SSL_CTX_get0_param(ctx_);
		if (param != nullptr) {
			if (hostIsIp(host)) {
				if (X509_VERIFY_PARAM_set1_ip_asc(param, host.c_str()) != 1) {
					error = lastOpenSslError("TLS IP verification setup failed");
					return false;
				}
			} else if (X509_VERIFY_PARAM_set1_host(param, host.c_str(), 0) != 1) {
				error = lastOpenSslError("TLS hostname verification setup failed");
				return false;
			}
		}
		ssl_ = SSL_new(ctx_);
		if (ssl_ == nullptr) {
			error = lastOpenSslError("TLS initialization failed");
			return false;
		}
		if (SSL_set_fd(ssl_, fd_) != 1) {
			error = lastOpenSslError("TLS socket setup failed");
			return false;
		}
		if (!hostIsIp(host) && !host.empty()) {
			(void)SSL_set_tlsext_host_name(ssl_, host.c_str());
		}
		SSL_set_connect_state(ssl_);

		Deadline deadline = deadlineAfter(transfer_timeout_seconds_);
		while (true) {
			int result = SSL_connect(ssl_);
			if (result == 1) {
				return true;
			}
			int ssl_error = SSL_get_error(ssl_, result);
			if (ssl_error == SSL_ERROR_WANT_READ) {
				if (!waitForFd(fd_, POLLIN, deadline)) {
					error = "TLS handshake timed out";
					return false;
				}
				continue;
			}
			if (ssl_error == SSL_ERROR_WANT_WRITE) {
				if (!waitForFd(fd_, POLLOUT, deadline)) {
					error = "TLS handshake timed out";
					return false;
				}
				continue;
			}
			if (ssl_error == SSL_ERROR_SYSCALL && ERR_peek_error() == 0) {
				error = "TLS handshake failed: connection closed";
				return false;
			}
			long verify = SSL_get_verify_result(ssl_);
			if (verify != X509_V_OK) {
				error = std::string("TLS certificate verification failed: ") +
				        X509_verify_cert_error_string(verify);
			} else {
				error = lastOpenSslError("TLS handshake failed");
			}
			return false;
		}
	}

	bool writeAll(const char *data, size_t size, Deadline deadline,
	              std::string &error) {
		size_t offset = 0;
		while (offset < size) {
			if (ssl_ != nullptr) {
				size_t chunk = std::min<size_t>(size - offset, 1U << 20);
				int written = SSL_write(ssl_, data + offset, static_cast<int>(chunk));
				if (written > 0) {
					offset += static_cast<size_t>(written);
					continue;
				}
				int ssl_error = SSL_get_error(ssl_, written);
				if (ssl_error == SSL_ERROR_WANT_READ) {
					if (!waitForFd(fd_, POLLIN, deadline)) {
						error = "write timed out";
						return false;
					}
					continue;
				}
				if (ssl_error == SSL_ERROR_WANT_WRITE) {
					if (!waitForFd(fd_, POLLOUT, deadline)) {
						error = "write timed out";
						return false;
					}
					continue;
				}
				error = lastOpenSslError("TLS write failed");
				return false;
			}
			ssize_t written = ::send(fd_, data + offset, size - offset, MSG_NOSIGNAL);
			if (written > 0) {
				offset += static_cast<size_t>(written);
				continue;
			}
			if (written < 0 && errno == EINTR) {
				continue;
			}
			if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
				if (!waitForFd(fd_, POLLOUT, deadline)) {
					error = "write timed out";
					return false;
				}
				continue;
			}
			error = std::string("write failed: ") + std::strerror(errno);
			return false;
		}
		return true;
	}

	// Returns >0 for data, 0 for EOF, and -1 for an error.
	ssize_t readSome(char *buffer, size_t capacity, Deadline deadline,
	                 std::string &error) {
		while (true) {
			if (ssl_ != nullptr) {
				size_t chunk = std::min<size_t>(capacity, 1U << 20);
				int count = SSL_read(ssl_, buffer, static_cast<int>(chunk));
				if (count > 0) {
					return count;
				}
				int ssl_error = SSL_get_error(ssl_, count);
				if (ssl_error == SSL_ERROR_ZERO_RETURN) {
					return 0;
				}
				if (ssl_error == SSL_ERROR_WANT_READ) {
					if (!waitForFd(fd_, POLLIN, deadline)) {
						error = "read timed out";
						return -1;
					}
					continue;
				}
				if (ssl_error == SSL_ERROR_WANT_WRITE) {
					if (!waitForFd(fd_, POLLOUT, deadline)) {
						error = "read timed out";
						return -1;
					}
					continue;
				}
				if (ssl_error == SSL_ERROR_SYSCALL && ERR_peek_error() == 0) {
					if (errno == 0 || errno == ECONNRESET) {
						return 0;
					}
					error = std::string("TLS read failed: ") + std::strerror(errno);
					return -1;
				}
				error = lastOpenSslError("TLS read failed");
				return -1;
			}
			ssize_t count = ::recv(fd_, buffer, capacity, 0);
			if (count > 0) {
				return count;
			}
			if (count == 0) {
				return 0;
			}
			if (errno == EINTR) {
				continue;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				if (!waitForFd(fd_, POLLIN, deadline)) {
					error = "read timed out";
					return -1;
				}
				continue;
			}
			error = std::string("read failed: ") + std::strerror(errno);
			return -1;
		}
	}

	void close() {
		if (ssl_ != nullptr) {
			SSL_free(ssl_);
			ssl_ = nullptr;
		}
		if (ctx_ != nullptr) {
			SSL_CTX_free(ctx_);
			ctx_ = nullptr;
		}
		if (fd_ >= 0) {
			::close(fd_);
			fd_ = -1;
		}
	}

private:
	int fd_ = -1;
	SSL_CTX *ctx_ = nullptr;
	SSL *ssl_ = nullptr;
	long transfer_timeout_seconds_ = 30;
};

class BufferedReader {
public:
	BufferedReader(Transport &transport, Deadline initial_deadline,
	               long timeout_seconds, bool idle_timeout)
		: transport_(transport),
		  timeout_seconds_(std::max<long>(1, timeout_seconds)),
		  idle_timeout_(idle_timeout),
		  deadline_(initial_deadline) {}

	enum class LineStatus {
		Line,
		Eof,
		Error
	};

	LineStatus readLine(std::string &line, std::string &error, size_t max_length = 1024) {
		line.clear();
		while (true) {
			if (position_ >= length_) {
				ssize_t count = transport_.readSome(buffer_, sizeof(buffer_),
				                                    currentDeadline(), error);
				if (count < 0) {
					return LineStatus::Error;
				}
				if (count == 0) {
					return LineStatus::Eof;
				}
				position_ = 0;
				length_ = static_cast<size_t>(count);
			}
			char c = buffer_[position_++];
			if (c == '\n') {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				return LineStatus::Line;
			}
			if (line.size() >= max_length) {
				error = "response header too long";
				return LineStatus::Error;
			}
			line.push_back(c);
		}
	}

	ssize_t read(char *output, size_t capacity, std::string &error) {
		if (position_ < length_) {
			size_t available = length_ - position_;
			size_t count = std::min(available, capacity);
			std::memcpy(output, buffer_ + position_, count);
			position_ += count;
			return static_cast<ssize_t>(count);
		}
		return transport_.readSome(output, capacity, currentDeadline(), error);
	}

private:
	Deadline currentDeadline() const {
		if (idle_timeout_) {
			return Clock::now() + std::chrono::seconds(timeout_seconds_);
		}
		return deadline_;
	}

	Transport &transport_;
	long timeout_seconds_ = 30;
	bool idle_timeout_ = false;
	Deadline deadline_;
	char buffer_[4096]{};
	size_t position_ = 0;
	size_t length_ = 0;
};

bool emitBytes(const char *data, size_t size, size_t max_bytes, size_t &total,
               const NativeBodySink &sink, NativeResult &result) {
	if (max_bytes > 0 && size > max_bytes - total) {
		result.error = "response too large";
		return false;
	}
	total += size;
	if (sink && !sink(data, size)) {
		result.error = "write error";
		return false;
	}
	return true;
}

bool streamBody(BufferedReader &reader, const NativeBodySink &sink,
                size_t max_bytes, NativeResult &result) {
	char buffer[16384];
	size_t total = 0;
	while (true) {
		std::string error;
		ssize_t count = reader.read(buffer, sizeof(buffer), error);
		if (count < 0) {
			result.error = error;
			return false;
		}
		if (count == 0) {
			return true;
		}
		if (!emitBytes(buffer, static_cast<size_t>(count), max_bytes, total, sink, result)) {
			return false;
		}
	}
}

std::string encodePathPreservingEscapes(const std::string &path) {
	static const char hex[] = "0123456789ABCDEF";
	auto valid_escape = [&](size_t index) {
		if (index + 2 >= path.size() || path[index] != '%') {
			return false;
		}
		auto is_hex = [](char c) {
			return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
			       (c >= 'A' && c <= 'F');
		};
		return is_hex(path[index + 1]) && is_hex(path[index + 2]);
	};
	std::string encoded;
	encoded.reserve(path.size());
	for (size_t i = 0; i < path.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(path[i]);
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' ||
		    c == '/' || c == ':' || c == '@' || c == '!' || c == '$' || c == '&' ||
		    c == '\'' || c == '(' || c == ')' || c == '*' || c == '+' || c == ',' ||
		    c == ';' || c == '=') {
			encoded.push_back(static_cast<char>(c));
		} else if (c == '%' && valid_escape(i)) {
			encoded.append(path, i, 3);
			i += 2;
		} else {
			encoded.push_back('%');
			encoded.push_back(hex[c >> 4]);
			encoded.push_back(hex[c & 0x0F]);
		}
	}
	return encoded;
}

std::string geminiRequestUrl(const ParsedUrl &parsed, uint16_t port) {
	std::string url = "gemini://" + hostForAuthority(parsed);
	if (port != 1965 || !parsed.port.empty()) {
		url += ":" + std::to_string(port);
	}
	std::string path = parsed.path.empty() ? "/" : parsed.path;
	url += encodePathPreservingEscapes(path);
	if (!parsed.query.empty()) {
		url += "?" + parsed.query;
	}
	return url;
}

bool parseGeminiStatus(const std::string &line, int &status, std::string &meta,
                       std::string &error) {
	if (line.size() < 2 || line[0] < '0' || line[0] > '9' ||
	    line[1] < '0' || line[1] > '9') {
		error = "invalid Gemini response header";
		return false;
	}
	if (line.size() > 2 && line[2] != ' ') {
		error = "invalid Gemini response header";
		return false;
	}
	status = (line[0] - '0') * 10 + (line[1] - '0');
	meta = line.size() > 3 ? line.substr(3) : std::string();
	return true;
}

bool parseSpartanStatus(const std::string &line, int &status, std::string &meta,
                        std::string &error) {
	if (line.empty() || line[0] < '2' || line[0] > '5') {
		error = "invalid Spartan response header";
		return false;
	}
	if (line.size() > 1 && line[1] != ' ') {
		error = "invalid Spartan response header";
		return false;
	}
	status = line[0] - '0';
	meta = line.size() > 2 ? line.substr(2) : std::string();
	return true;
}

bool readHeaderLine(BufferedReader &reader, std::string &line, std::string &error) {
	BufferedReader::LineStatus status = reader.readLine(line, error);
	if (status == BufferedReader::LineStatus::Line) {
		return true;
	}
	if (status == BufferedReader::LineStatus::Error) {
		return false;
	}
	error = "connection closed while reading response header";
	return false;
}

void fetchGemini(const std::string &current, const ParsedUrl &parsed,
                 const NativeOptions &options, const NativeBodySink &sink,
                 NativeResult &result, int &redirects, std::string &next_url,
                 bool &is_redirect) {
	is_redirect = false;
	if (parsed.host.empty()) {
		result.error = "missing Gemini host";
		return;
	}
	if (!parsed.userinfo.empty()) {
		result.error = "userinfo is not supported in Gemini URLs";
		return;
	}
	uint16_t port = 1965;
	if (!parsed.port.empty() && !parsePortText(parsed.port, port)) {
		result.error = "invalid Gemini port";
		return;
	}
	Deadline deadline = options.idle_timeout
		? Deadline{}
		: deadlineAfter(options.transfer_timeout_seconds);
	Transport transport;
	std::string error;
	if (!transport.connect(parsed.host, std::to_string(port), options, error)) {
		result.error = error;
		return;
	}
	if (!transport.startTls(parsed.host, error)) {
		result.error = error;
		return;
	}
	if (options.idle_timeout) {
		deadline = deadlineAfter(options.transfer_timeout_seconds);
	}
	std::string request = geminiRequestUrl(parsed, port) + "\r\n";
	if (!transport.writeAll(request.data(), request.size(), deadline, error)) {
		result.error = error;
		return;
	}
	BufferedReader reader(transport, deadline, options.transfer_timeout_seconds,
	                     options.idle_timeout);
	std::string line;
	if (!readHeaderLine(reader, line, error)) {
		result.error = error;
		return;
	}
	int status = 0;
	std::string meta;
	if (!parseGeminiStatus(line, status, meta, error)) {
		result.error = error;
		return;
	}
	result.status_code = status;
	result.effective_url = current;
	if (status >= 10 && status < 20) {
		result.input_required = true;
		result.input_prompt = meta;
		result.input_sensitive = status == 11;
		result.error = meta.empty()
			? "input required"
			: "input required: " + meta;
		return;
	}
	if (status >= 20 && status < 30) {
		result.content_type = meta.empty() ? "application/octet-stream" : meta;
		if (!streamBody(reader, sink, options.max_response_bytes, result)) {
			return;
		}
		result.ok = true;
		return;
	}
	if (status >= 30 && status < 40) {
		std::string target = trimWhitespace(meta);
		if (target.empty()) {
			result.error = "Gemini redirect without target";
			return;
		}
		std::string resolved = resolve_url(current, target);
		ParsedUrl target_url;
		if (!parseUrl(resolved, target_url, error) || target_url.scheme != "gemini") {
			result.error = "unsupported Gemini redirect target";
			return;
		}
		if (redirects >= options.max_redirects) {
			result.error = "too many redirects";
			return;
		}
		++redirects;
		next_url = resolved;
		is_redirect = true;
		return;
	}
	if (status >= 40 && status < 70) {
		result.error = "Gemini error " + std::to_string(status) +
		               (meta.empty() ? std::string() : ": " + meta);
		return;
	}
	result.error = "invalid Gemini status " + std::to_string(status);
}

void fetchSpartan(const std::string &current, const ParsedUrl &parsed,
                  const NativeOptions &options, const NativeBodySink &sink,
                  NativeResult &result, int &redirects, std::string &next_url,
                  bool &is_redirect) {
	is_redirect = false;
	if (parsed.host.empty()) {
		result.error = "missing Spartan host";
		return;
	}
	if (!parsed.userinfo.empty()) {
		result.error = "userinfo is not supported in Spartan URLs";
		return;
	}
	uint16_t port = 300;
	if (!parsed.port.empty() && !parsePortText(parsed.port, port)) {
		result.error = "invalid Spartan port";
		return;
	}
	std::string path = parsed.path.empty() ? "/" : parsed.path;
	path = encodePathPreservingEscapes(path);
	std::string data = url_decode(parsed.query);
	std::string request = hostForAuthority(parsed) + " " + path + " " +
	                      std::to_string(data.size()) + "\r\n";
	Deadline deadline = options.idle_timeout
		? Deadline{}
		: deadlineAfter(options.transfer_timeout_seconds);
	Transport transport;
	std::string error;
	if (!transport.connect(parsed.host, std::to_string(port), options, error)) {
		result.error = error;
		return;
	}
	if (options.idle_timeout) {
		deadline = deadlineAfter(options.transfer_timeout_seconds);
	}
	if (!transport.writeAll(request.data(), request.size(), deadline, error) ||
	    (!data.empty() && !transport.writeAll(data.data(), data.size(), deadline, error))) {
		result.error = error;
		return;
	}
	BufferedReader reader(transport, deadline, options.transfer_timeout_seconds,
	                     options.idle_timeout);
	std::string line;
	if (!readHeaderLine(reader, line, error)) {
		result.error = error;
		return;
	}
	int status = 0;
	std::string meta;
	if (!parseSpartanStatus(line, status, meta, error)) {
		result.error = error;
		return;
	}
	result.status_code = status;
	result.effective_url = current;
	if (status == 2) {
		result.content_type = meta.empty() ? "text/gemini" : meta;
		if (!streamBody(reader, sink, options.max_response_bytes, result)) {
			return;
		}
		result.ok = true;
		return;
	}
	if (status == 3) {
		std::string target = trimWhitespace(meta);
		if (target.empty()) {
			result.error = "Spartan redirect without target";
			return;
		}
		std::string resolved = resolve_url(current, target);
		ParsedUrl target_url;
		if (!parseUrl(resolved, target_url, error)) {
			result.error = error;
			return;
		}
		uint16_t target_port = 300;
		if (!target_url.port.empty() && !parsePortText(target_url.port, target_port)) {
			result.error = "invalid Spartan redirect port";
			return;
		}
		std::string source_host = lowerAscii(parsed.host);
		std::string dest_host = lowerAscii(target_url.host);
		if (target_url.scheme != "spartan" || source_host != dest_host ||
		    port != target_port) {
			result.error = "Spartan redirects must target the same host";
			return;
		}
		if (redirects >= options.max_redirects) {
			result.error = "too many redirects";
			return;
		}
		++redirects;
		next_url = resolved;
		is_redirect = true;
		return;
	}
	if (status == 4) {
		result.error = "Spartan client error" +
		               (meta.empty() ? std::string() : ": " + meta);
		return;
	}
	result.error = "Spartan server error" +
	               (meta.empty() ? std::string() : ": " + meta);
}

void fetchFinger(const std::string &current, const ParsedUrl &parsed,
                 const NativeOptions &options, const NativeBodySink &sink,
                 NativeResult &result) {
	if (parsed.host.empty()) {
		result.error = "missing Finger host";
		return;
	}
	if (!parsed.userinfo.empty()) {
		result.error = "userinfo is not supported in Finger URLs";
		return;
	}
	uint16_t port = 79;
	if (!parsed.port.empty() && !parsePortText(parsed.port, port)) {
		result.error = "invalid Finger port";
		return;
	}
	std::string user;
	if (!parsed.path.empty()) {
		user = url_decode(parsed.path[0] == '/' ? parsed.path.substr(1) : parsed.path);
	}
	for (char c : user) {
		if (c == '\r' || c == '\n' || c == '\0') {
			result.error = "invalid Finger user name";
			return;
		}
	}
	std::string request = user + "\r\n";
	Deadline deadline = options.idle_timeout
		? Deadline{}
		: deadlineAfter(options.transfer_timeout_seconds);
	Transport transport;
	std::string error;
	if (!transport.connect(parsed.host, std::to_string(port), options, error)) {
		result.error = error;
		return;
	}
	if (options.idle_timeout) {
		deadline = deadlineAfter(options.transfer_timeout_seconds);
	}
	if (!transport.writeAll(request.data(), request.size(), deadline, error)) {
		result.error = error;
		return;
	}
	BufferedReader reader(transport, deadline, options.transfer_timeout_seconds,
	                     options.idle_timeout);
	result.content_type = "text/plain";
	result.effective_url = current;
	if (!streamBody(reader, sink, options.max_response_bytes, result)) {
		return;
	}
	result.ok = true;
}

void fetchFile(const std::string &current, const ParsedUrl &parsed,
               const NativeOptions &options, const NativeBodySink &sink,
               NativeResult &result) {
	const std::string host = lowerAscii(parsed.host);
	if (!parsed.userinfo.empty() || (!host.empty() && host != "localhost")) {
		result.error = "file URLs must reference the local host";
		return;
	}
	if (!parsed.port.empty()) {
		result.error = "file URLs cannot specify a port";
		return;
	}
	if (parsed.path.empty() || parsed.path[0] != '/') {
		result.error = "invalid file URL path";
		return;
	}
	std::string decoded = url_decode(parsed.path);
	if (decoded.find('\0') != std::string::npos) {
		result.error = "invalid file URL path";
		return;
	}
	std::filesystem::path fs_path(decoded);
	std::error_code fs_error;
	std::filesystem::file_status file_status = std::filesystem::status(fs_path, fs_error);
	if (fs_error) {
		if (fs_error == std::errc::no_such_file_or_directory) {
			result.error = "file not found: " + decoded;
		} else {
			result.error = "file error: " + fs_error.message();
		}
		return;
	}
	if (!std::filesystem::exists(file_status)) {
		result.error = "file not found: " + decoded;
		return;
	}
	result.effective_url = current;
	if (std::filesystem::is_directory(file_status)) {
		if (!options.directory_listing) {
			result.error = "path is a directory";
			return;
		}
		std::vector<ListingEntry> entries;
		if (fs_path.has_parent_path() && fs_path.parent_path() != fs_path) {
			std::string parent = fs_path.parent_path().string();
			std::string href = "file://" + url_encode_component(parent, true);
			if (href.back() != '/') {
				href.push_back('/');
			}
			entries.push_back({"..", href, true, ""});
		}
		std::filesystem::directory_iterator iterator(
			fs_path, std::filesystem::directory_options::skip_permission_denied, fs_error);
		if (fs_error) {
			result.error = "file error: " + fs_error.message();
			return;
		}
		for (const auto &entry : iterator) {
			std::string name = entry.path().filename().string();
			if (name.empty()) {
				continue;
			}
			if (!options.show_hidden_files && name[0] == '.') {
				continue;
			}
			std::error_code entry_error;
			bool is_directory = entry.is_directory(entry_error);
			entry_error.clear();
			bool is_regular = entry.is_regular_file(entry_error);
			std::string detail;
			if (is_regular) {
				std::error_code size_error;
				std::uintmax_t size = entry.file_size(size_error);
				if (!size_error) {
					detail = std::to_string(size) + " bytes";
				}
			}
			std::string href = "file://" +
				url_encode_component(entry.path().string(), true);
			if (is_directory && (href.empty() || href.back() != '/')) {
				href.push_back('/');
			}
			entries.push_back({name, href, is_directory, detail});
		}
		std::sort(entries.begin(), entries.end(),
		          [](const ListingEntry &left, const ListingEntry &right) {
			          if (left.name == ".." || right.name == "..") {
				          return left.name == ".." && right.name != "..";
			          }
			          std::string l = lowerAscii(left.name);
			          std::string r = lowerAscii(right.name);
			          if (left.directory != right.directory) {
				          return left.directory;
			          }
			          return l < r;
		          });
		std::string html = directory_listing_html("Directory: " + decoded, entries);
		size_t total = 0;
		result.content_type = "text/html";
		if (!emitBytes(html.data(), html.size(), options.max_response_bytes, total,
		               sink, result)) {
			return;
		}
		result.ok = true;
		return;
	}
	if (!std::filesystem::is_regular_file(file_status)) {
		result.error = "file is not a regular file or directory";
		return;
	}
	int fd = ::open(fs_path.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		result.error = std::string("cannot open file: ") + std::strerror(errno);
		return;
	}
	FdGuard fd_guard(fd);
	char buffer[16384];
	size_t total = 0;
	while (true) {
		ssize_t count = ::read(fd_guard.get(), buffer, sizeof(buffer));
		if (count < 0) {
			if (errno == EINTR) {
				continue;
			}
			result.error = std::string("cannot read file: ") + std::strerror(errno);
			return;
		}
		if (count == 0) {
			break;
		}
		if (!emitBytes(buffer, static_cast<size_t>(count), options.max_response_bytes,
		               total, sink, result)) {
			return;
		}
	}
	result.ok = true;
}

#ifdef BARE_HAVE_SMB

bool allAddressesPublic(const std::string &host, const std::string &port,
                        const NativeOptions &options, std::string &error) {
	struct addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *addresses = nullptr;
	int gai = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses);
	if (gai != 0) {
		error = std::string("host resolution failed: ") + ::gai_strerror(gai);
		return false;
	}
	if (addresses == nullptr) {
		error = "host resolution failed: no addresses";
		return false;
	}
	bool blocked = false;
	if (!options.allow_private_addresses) {
		for (struct addrinfo *entry = addresses; entry != nullptr; entry = entry->ai_next) {
			if (!is_public_sockaddr(entry->ai_addr)) {
				blocked = true;
				break;
			}
		}
	}
	::freeaddrinfo(addresses);
	if (blocked) {
		error = "blocked non-public address";
		return false;
	}
	return true;
}

struct SmbCredentials {
	std::string workgroup;
	std::string user;
	std::string password;
};

void copySmbField(char *destination, int length, const std::string &value) {
	if (destination == nullptr || length <= 0 || value.empty()) {
		return;
	}
	size_t count = std::min(value.size(), static_cast<size_t>(length - 1));
	std::memcpy(destination, value.data(), count);
	destination[count] = '\0';
}

void smbAuthCallback(SMBCCTX *context, const char *server, const char *share,
                     char *workgroup, int workgroup_length, char *user,
                     int user_length, char *password, int password_length) {
	(void)server;
	(void)share;
	auto *credentials = static_cast<SmbCredentials *>(
		smbc_getOptionUserData(context));
	if (credentials == nullptr) {
		return;
	}
	copySmbField(workgroup, workgroup_length, credentials->workgroup);
	copySmbField(user, user_length, credentials->user);
	copySmbField(password, password_length, credentials->password);
}

struct SmbContextGuard {
	SMBCCTX *context = nullptr;
	~SmbContextGuard() {
		if (context != nullptr) {
			smbc_free_context(context, 1);
		}
	}
};

std::string smbDirectoryUrl(const std::string &url) {
	std::string result = url;
	size_t query = result.find('?');
	if (query != std::string::npos) {
		result.resize(query);
	}
	size_t fragment = result.find('#');
	if (fragment != std::string::npos) {
		result.resize(fragment);
	}
	size_t scheme = result.find("://");
	size_t path = result.find('/', scheme == std::string::npos ? 0 : scheme + 3);
	if (path == std::string::npos || result.back() != '/') {
		result.push_back('/');
	}
	return result;
}

void fetchSmb(const std::string &current, const ParsedUrl &parsed,
              const NativeOptions &options, const NativeBodySink &sink,
              NativeResult &result) {
	if (parsed.host.empty()) {
		result.error = "missing SMB host";
		return;
	}
	std::string port = parsed.port.empty() ? "445" : parsed.port;
	uint16_t checked_port = 445;
	if (!parsePortText(port, checked_port)) {
		result.error = "invalid SMB port";
		return;
	}
	std::string error;
	if (!allAddressesPublic(parsed.host, std::to_string(checked_port), options, error)) {
		result.error = error;
		return;
	}

	SmbCredentials credentials;
	if (!parsed.userinfo.empty()) {
		std::string userinfo = parsed.userinfo;
		std::string domain;
		size_t semicolon = userinfo.find(';');
		if (semicolon != std::string::npos) {
			domain = url_decode(userinfo.substr(0, semicolon));
			userinfo = userinfo.substr(semicolon + 1);
		}
		std::string user = userinfo;
		std::string password;
		size_t colon = userinfo.find(':');
		if (colon != std::string::npos) {
			user = userinfo.substr(0, colon);
			password = userinfo.substr(colon + 1);
		}
		credentials.workgroup = domain;
		credentials.user = url_decode(user);
		credentials.password = url_decode(password);
	}

	std::string smb_url = "smb://";
	if (!parsed.userinfo.empty()) {
		smb_url += parsed.userinfo;
		smb_url.push_back('@');
	}
	smb_url += hostForAuthority(parsed);
	if (!parsed.port.empty()) {
		smb_url += ":" + parsed.port;
	}
	std::string path = parsed.path.empty() ? "/" : parsed.path;
	smb_url += encodePathPreservingEscapes(path);

	SmbContextGuard guard;
	guard.context = smbc_new_context();
	if (guard.context == nullptr) {
		result.error = std::string("failed to initialize SMB client: ") +
		               std::strerror(errno);
		return;
	}
	SMBCCTX *context = guard.context;
	smbc_setOptionUserData(context, &credentials);
	smbc_setFunctionAuthDataWithContext(context, smbAuthCallback);
	smbc_setOptionUrlEncodeReaddirEntries(context, 0);
	smbc_setDebug(context, 0);
	smbc_setOptionDebugToStderr(context, 0);
	long timeout_ms = std::max<long>(1, options.transfer_timeout_seconds) * 1000L;
	if (timeout_ms > INT_MAX) {
		timeout_ms = INT_MAX;
	}
	smbc_setTimeout(context, static_cast<int>(timeout_ms));
	if (smbc_init_context(context) == nullptr) {
		result.error = std::string("failed to initialize SMB client: ") +
		               std::strerror(errno);
		return;
	}

	smbc_stat_fn stat_function = smbc_getFunctionStat(context);
	smbc_open_fn open_function = smbc_getFunctionOpen(context);
	smbc_read_fn read_function = smbc_getFunctionRead(context);
	smbc_close_fn close_function = smbc_getFunctionClose(context);
	smbc_opendir_fn opendir_function = smbc_getFunctionOpendir(context);
	smbc_readdir_fn readdir_function = smbc_getFunctionReaddir(context);
	smbc_closedir_fn closedir_function = smbc_getFunctionClosedir(context);
	if (stat_function == nullptr || open_function == nullptr ||
	    read_function == nullptr || close_function == nullptr ||
	    opendir_function == nullptr || readdir_function == nullptr ||
	    closedir_function == nullptr) {
		result.error = "SMB client API is unavailable";
		return;
	}
	struct stat info{};
	if (stat_function(context, smb_url.c_str(), &info) != 0) {
		result.error = std::string("SMB error: ") + std::strerror(errno);
		return;
	}
	result.effective_url = current;
	if (S_ISDIR(info.st_mode)) {
		if (!options.directory_listing) {
			result.error = "path is a directory";
			return;
		}
		SMBCFILE *directory = opendir_function(context, smb_url.c_str());
		if (directory == nullptr) {
			result.error = std::string("SMB error: ") + std::strerror(errno);
			return;
		}
		std::string base = smbDirectoryUrl(smb_url);
		std::vector<ListingEntry> entries;
		std::string parent = resolve_url(base, "../");
		if (parent != base && parent.rfind("smb://", 0) == 0) {
			entries.push_back({"..", parent, true, ""});
		}
		while (true) {
			struct smbc_dirent *entry = readdir_function(context, directory);
			if (entry == nullptr) {
				break;
			}
			std::string name = entry->namelen > 0
				? std::string(entry->name, entry->namelen)
				: std::string(entry->name);
			if (name.empty() || name == "." || name == "..") {
				continue;
			}
			if (!options.show_hidden_files && name[0] == '.') {
				continue;
			}
			bool is_directory = entry->smbc_type == SMBC_DIR ||
			                    entry->smbc_type == SMBC_FILE_SHARE ||
			                    entry->smbc_type == SMBC_SERVER ||
			                    entry->smbc_type == SMBC_WORKGROUP;
			std::string detail;
			if (entry->comment != nullptr && entry->commentlen > 0) {
				detail.assign(entry->comment, entry->commentlen);
			}
			std::string href = base + url_encode_component(name, false);
			if (is_directory) {
				href.push_back('/');
			}
			entries.push_back({name, href, is_directory, detail});
		}
		closedir_function(context, directory);
		std::sort(entries.begin(), entries.end(),
		          [](const ListingEntry &left, const ListingEntry &right) {
			          if (left.name == ".." || right.name == "..") {
				          return left.name == ".." && right.name != "..";
			          }
			          if (left.directory != right.directory) {
				          return left.directory;
			          }
			          return lowerAscii(left.name) < lowerAscii(right.name);
		          });
		std::string html = directory_listing_html("SMB directory: " + parsed.host, entries);
		size_t total = 0;
		result.content_type = "text/html";
		if (!emitBytes(html.data(), html.size(), options.max_response_bytes, total,
		               sink, result)) {
			return;
		}
		result.ok = true;
		return;
	}
	if (!S_ISREG(info.st_mode)) {
		result.error = "SMB path is not a regular file or directory";
		return;
	}
	SMBCFILE *file = open_function(context, smb_url.c_str(), O_RDONLY, 0);
	if (file == nullptr) {
		result.error = std::string("SMB error: ") + std::strerror(errno);
		return;
	}
	char buffer[16384];
	size_t total = 0;
	while (true) {
		ssize_t count = read_function(context, file, buffer, sizeof(buffer));
		if (count < 0) {
			result.error = std::string("SMB read error: ") + std::strerror(errno);
			close_function(context, file);
			return;
		}
		if (count == 0) {
			break;
		}
		if (!emitBytes(buffer, static_cast<size_t>(count), options.max_response_bytes,
		               total, sink, result)) {
			close_function(context, file);
			return;
		}
	}
	close_function(context, file);
	result.ok = true;
}

#endif

} // namespace

bool is_native_scheme(const std::string &scheme) {
	return scheme == "gemini" || scheme == "spartan" || scheme == "finger" ||
	       scheme == "file" || scheme == "smb";
}

NativeResult native_fetch(const std::string &url, const NativeOptions &options,
                          const NativeBodySink &sink) {
	NativeResult result;
	std::string current = url;
	int redirects = 0;
	long max_redirects = std::max<long>(0, options.max_redirects);
	while (true) {
		ParsedUrl parsed;
		std::string error;
		if (!parseUrl(current, parsed, error)) {
			result.error = error;
			return result;
		}
		if (parsed.scheme == "gemini") {
			bool is_redirect = false;
			std::string next_url;
			fetchGemini(current, parsed, options, sink, result, redirects,
			            next_url, is_redirect);
			if (!is_redirect) {
				return result;
			}
			if (redirects > max_redirects) {
				result.error = "too many redirects";
				return result;
			}
			current = std::move(next_url);
			continue;
		}
		if (parsed.scheme == "spartan") {
			bool is_redirect = false;
			std::string next_url;
			fetchSpartan(current, parsed, options, sink, result, redirects,
			             next_url, is_redirect);
			if (!is_redirect) {
				return result;
			}
			if (redirects > max_redirects) {
				result.error = "too many redirects";
				return result;
			}
			current = std::move(next_url);
			continue;
		}
		if (parsed.scheme == "finger") {
			fetchFinger(current, parsed, options, sink, result);
			return result;
		}
		if (parsed.scheme == "file") {
			fetchFile(current, parsed, options, sink, result);
			return result;
		}
		if (parsed.scheme == "smb") {
#ifdef BARE_HAVE_SMB
			fetchSmb(current, parsed, options, sink, result);
#else
			(void)parsed;
			(void)sink;
			result.error = "SMB support is not available (built without libsmbclient)";
#endif
			return result;
		}
		result.error = "unsupported protocol: " + parsed.scheme;
		return result;
	}
}
