#undef NDEBUG
#include "bookmarks.h"
#include "config.h"
#include "download.h"
#include "file_io.h"
#include "forms.h"
#include "history.h"
#include "http.h"
#include "parser.h"
#include "parser_helpers.h"
#include "tui_text.h"
#include "tui_layout.h"
#include "url.h"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string tempPath(const char *name) {
	return (std::filesystem::temp_directory_path() /
	        ("bare_" + std::string(name) + "_" + std::to_string(::getpid()))).string();
}

std::string readAll(const std::string &path) {
	std::ifstream in(path);
	return std::string((std::istreambuf_iterator<char>(in)), {});
}

Document parse(const std::string &html) {
	return parse_document(html.data(), html.size());
}

void testParserAndForms() {
	using namespace parser_detail;
	assert(parseSize("abc5", 20) == 20);
	assert(parseSize("  +12abc", 20) == 12);
	assert(parseSize("10abc", 20) == 10);
	assert(parseSize("1000001", 20) == 20);
	assert(parseSize("999999999999999999999999", 20) == 20);
	assert(parseSize("", 20) == 20);
	{
		Document d = parse("<input name=a size='abc5'><input name=b size='+12junk'>");
		assert(d.controls.size() == 2);
		assert(d.controls[0].width == 20);
		assert(d.controls[1].width == 12);
	}
	{
		Document d = parse("<textarea name=t>\nline1\r\n  line2\t!\x01</textarea>");
		assert(d.controls.size() == 1);
		assert(d.controls[0].value == "line1\n  line2\t!");
	}
	{
		Document d = parse("<p>safe\x1b[31mRED\x07 " "\x01" "end</p><a href='/ok\x1b[2J'>link\x7f</a>");
		assert(d.text.find('\x1b') == std::string::npos);
		assert(d.text.find('\x07') == std::string::npos);
		assert(d.text.find('\x01') == std::string::npos);
		assert(d.text.find('\x7f') == std::string::npos);
		assert(d.text.find("safe") != std::string::npos);
		assert(d.text.find("RED") != std::string::npos);
		assert(d.text.find("end") != std::string::npos);
		assert(d.links.size() == 1);
		// Control bytes are removed; the printable remainder stays literal text.
		assert(d.links[0].href == "/ok[2J");
		assert(d.links[0].href.find('\x1b') == std::string::npos);
	}
	{
		Document d = parse("<form action='/x' method=post><input name=u value=v>"
		                  "<button type=button>No</button><button type=submit>Go</button></form>");
		assert(d.controls.size() == 3);
		assert(d.controls[1].type == ControlType::Button);
		assert(d.controls[2].type == ControlType::Submit);
		assert(build_form_data(d, 0, 2) == "u=v");
		assert(d.controls[1].label == "No");
	}
	{
		std::string html = "<p>before</p>";
		for (int i = 0; i < 2000; ++i) html += "<div>";
		html += "<button><span><img alt='deep'></span></button>";
		for (int i = 0; i < 2000; ++i) html += "</div>";
		html += "<p>after</p>";
		Document d = parse(html);
		assert(d.text.find("before") != std::string::npos);
		assert(d.text.find("after") != std::string::npos);
	}
}

void testFormsAdvanced() {
	{
		Document d = parse(
			"<form id=outer action=/a method=post enctype=multipart/form-data>"
			"<input name=in value=one>"
			"<select name=s multiple>"
			"<option value=a selected>A"
			"<option value=b>B"
			"<option value=c selected>C"
			"</select>"
			"</form>"
			"<input name=out value=two form=outer>"
			"<input name=orphan value=three form=missing>"
			"<form id=late action=/late method=post>"
			"<textarea name=t>x</textarea>"
			"</form>"
			"<button form=late name=go value=yes>Go</button>");
		assert(d.forms.size() == 2);
		assert(d.controls.size() == 6);
		assert(d.controls[1].type == ControlType::Select);
		assert(d.controls[1].multiple);
		assert(d.controls[1].selected_indices.size() == 2);
		assert(d.controls[1].selected_indices[0] == 0);
		assert(d.controls[1].selected_indices[1] == 2);
		assert(d.controls[2].form == 0);
		assert(d.controls[3].form == -1);
		assert(d.controls[4].form == 1);
		assert(d.controls[5].form == 1);

		FormSubmission multipart = build_form_submission(d, 0, -1);
		assert(multipart.content_type.rfind("multipart/form-data; boundary=", 0) == 0);
		std::string boundary = multipart.content_type.substr(
			std::string("multipart/form-data; boundary=").size());
		assert(!boundary.empty());
		assert(multipart.body.find("--" + boundary + "\r\n") == 0);
		assert(multipart.body.find("Content-Disposition: form-data; name=\"in\"\r\n\r\none\r\n") != std::string::npos);
		assert(multipart.body.find("Content-Disposition: form-data; name=\"s\"\r\n\r\na\r\n") != std::string::npos);
		assert(multipart.body.find("Content-Disposition: form-data; name=\"s\"\r\n\r\nc\r\n") != std::string::npos);
		assert(multipart.body.find("name=\"out\"\r\n\r\ntwo\r\n") != std::string::npos);
		assert(multipart.body.find("orphan") == std::string::npos);
		assert(multipart.body.find("--" + boundary + "--\r\n") != std::string::npos);

		FormSubmission late = build_form_submission(d, 1, 5);
		assert(late.content_type == "application/x-www-form-urlencoded");
		assert(late.body == "t=x&go=yes");
	}
	{
		Document d = parse("<input name=early form=late value=e>"
		                   "<form id=late action=/x method=post>"
		                   "<input name=in value=i></form>");
		assert(d.controls.size() == 2);
		assert(d.controls[0].form == 0);
		assert(d.controls[1].form == 0);
		assert(build_form_data(d, 0, -1) == "early=e&in=i");
	}
	{
		Document d = parse("<form action=/a><input name=inside>"
		                   "<input name=ext form=missing></form>");
		assert(d.controls.size() == 2);
		assert(d.controls[0].form == 0);
		assert(d.controls[1].form == -1);
		assert(build_form_data(d, 0, -1) == "inside=");
	}
	{
		Document d = parse("<form action=/search method=get enctype=multipart/form-data>"
		                   "<input name=q value='a b'></form>");
		FormSubmission result = build_form_submission(d, 0, -1);
		assert(result.content_type == "application/x-www-form-urlencoded");
		assert(result.body == "q=a%20b");
	}
	{
		Document d = parse("<form action=/u method=post enctype=multipart/form-data>"
		                   "<input name='a\"b' value=v>"
		                   "<textarea name=t>line1\nline2</textarea></form>");
		FormSubmission result = build_form_submission(d, 0, -1);
		assert(result.body.find("name=\"a%22b\"") != std::string::npos);
		assert(result.body.find("line1\nline2") != std::string::npos);
	}
}

void testUrl() {
	assert(resolve_url("https://example.com/dir/page", "sub/") == "https://example.com/dir/sub/");
	assert(resolve_url("https://example.com/dir/page", "sub") == "https://example.com/dir/sub");
	assert(resolve_url("https://example.com/dir/page", "../up/") == "https://example.com/up/");
	assert(resolve_url("https://example.com/dir/page", "/a/../b/") == "https://example.com/b/");
	assert(resolve_url("https://example.com/dir/page", "//cdn.test/x") == "https://cdn.test/x");
	assert(resolve_url("https://example.com/dir/page?old=1", "next") == "https://example.com/dir/next");
	assert(resolve_url("https://example.com/dir/page", "?q=1#frag") == "https://example.com/dir/page?q=1#frag");
	assert(resolve_url("https://example.com/dir/page", "#sec") == "https://example.com/dir/page#sec");
	assert(resolve_url("https://example.com", "foo") == "https://example.com/foo");
	assert(resolve_url("https://example.com/dir/page", "?x=1#y") == "https://example.com/dir/page?x=1#y");
	assert(resolve_url("https://example.com/dir/page", "a/b/../../../c") == "https://example.com/c");
	std::string clean, fragment;
	split_fragment("https://example.com/p#sec", clean, fragment);
	assert(clean == "https://example.com/p" && fragment == "sec");
	assert(normalize_input_url("example.com:8080/path") == "https://example.com:8080/path");
	assert(normalize_input_url("  example.com/x  ") == "https://example.com/x");
	assert(normalize_input_url("ftp://example.com/x") == "ftp://example.com/x");
}

void testTuiText() {
	using namespace tui_detail;
	std::setlocale(LC_ALL, "C.UTF-8");
	std::string ru = "привет";
	assert(ru.size() == 12);
	assert(displayWidth(ru) == 6);
	assert(truncateToWidth(ru, 4) == "прив");
	assert(truncateToWidth(ru, 4).size() == 8);
	assert(truncateToWidth(ru, 0).empty());
	int used = 0;
	assert(tailToWidth(ru, 3, used) == "вет");
	assert(used == 3);
	assert(tailToWidth(ru, 10, used) == ru && used == 6);
	std::string cjk = "中文";
	assert(cjk.size() == 6);
	assert(displayWidth(cjk) == 4);
	assert(truncateToWidth(cjk, 3) == "中");
	assert(truncateToWidth(cjk, 4) == cjk);
	assert(tailToWidth(cjk, 3, used) == "文" && used == 2);
	std::string bad = "a\xff\x80z";
	assert(truncateToWidth(bad, 10) == "a??z");
	assert(truncateToWidth("a\nb\x1b" "c", 10) == "a b c");

	Document tab_doc;
	tab_doc.text = "a\tb";
	Layout tab4 = buildLayout(tab_doc, 20, 4);
	assert(tab4.lines.size() == 1);
	assert(tab4.lines[0].text == L"a   b");
	Layout tab2 = buildLayout(tab_doc, 20, 2);
	assert(tab2.lines.size() == 1);
	assert(tab2.lines[0].text == L"a b");

	Document wrap_doc;
	wrap_doc.text = "abcdef";
	Layout narrow = buildLayout(wrap_doc, 3, 4);
	assert(narrow.lines.size() == 2);
	assert(narrow.lines[0].text == L"abc");
	assert(narrow.lines[1].text == L"def");
}

void testFileIo() {
	std::string dir = tempPath("file_io_test");
	std::string nested = dir + "/a/b/file";
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::string err;
	assert(write_file_atomic(nested, "hello\n", &err));
	assert(readAll(nested) == "hello\n");
	assert(write_file_atomic(nested, "world\n", &err));
	assert(readAll(nested) == "world\n");
	int count = 0;
	for (const auto &entry : std::filesystem::directory_iterator(dir + "/a/b")) {
		assert(entry.path().filename().string().find(".tmp") == std::string::npos);
		++count;
	}
	assert(count == 1);
	std::string target_dir = dir + "/target_dir";
	std::filesystem::create_directory(target_dir);
	assert(!write_file_atomic(target_dir, "nope", &err));
	assert(std::filesystem::is_directory(target_dir));
	int temp_count = 0;
	for (const auto &entry : std::filesystem::directory_iterator(dir)) {
		if (entry.path().filename().string().find(".tmp") != std::string::npos) {
			++temp_count;
		}
	}
	assert(temp_count == 0);
	std::filesystem::remove_all(dir, ec);
}

void testDownload() {
	assert(suggested_filename("https://example.com/") == "index.html");
	assert(suggested_filename("https://example.com") == "index.html");
	assert(suggested_filename("https://example.com/a%2Fb%00c") == "a_bc");
	assert(suggested_filename("https://example.com/%2e%2e") == "index.html");
	assert(suggested_filename("https://example.com/..") == "index.html");
	assert(suggested_filename("https://example.com/file%1bname.txt") == "filename.txt");
	assert(suggested_filename("https://example.com/dir/na%5Cme.txt") == "na_me.txt");
	std::string dir = tempPath("dl_regression");
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir);
	DownloadResult r = download_url("file:///etc/hostname", dir + "/out.txt", "auto");
	assert(!r.ok);
	assert(r.error.find("Unsupported protocol") != std::string::npos);
	int count = 0;
	for (const auto &entry : std::filesystem::directory_iterator(dir)) {
		(void)entry;
		++count;
	}
	assert(count == 0);
	std::filesystem::remove_all(dir, ec);
}

class MiniHttpServer {
public:
	MiniHttpServer() {
		listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
		assert(listen_fd_ >= 0);
		int reuse = 1;
		::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
		struct sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		address.sin_port = 0;
		assert(::bind(listen_fd_, reinterpret_cast<struct sockaddr *>(&address),
		              sizeof(address)) == 0);
		assert(::listen(listen_fd_, 8) == 0);
		socklen_t length = sizeof(address);
		assert(::getsockname(listen_fd_, reinterpret_cast<struct sockaddr *>(&address),
		                     &length) == 0);
		port_ = ntohs(address.sin_port);
		thread_ = std::thread([this]() { run(); });
	}

	~MiniHttpServer() {
		stop_.store(true);
		if (thread_.joinable()) {
			thread_.join();
		}
		if (listen_fd_ >= 0) {
			::close(listen_fd_);
		}
	}

	std::string baseUrl() const {
		return "http://127.0.0.1:" + std::to_string(port_);
	}

	int acceptedCount() const {
		return accepted_.load();
	}

	std::string lastHeaders() {
		std::lock_guard<std::mutex> lock(mutex_);
		return last_headers_;
	}

	std::string lastBody() {
		std::lock_guard<std::mutex> lock(mutex_);
		return last_body_;
	}

private:
	int listen_fd_ = -1;
	int port_ = 0;
	std::atomic<bool> stop_{false};
	std::atomic<int> accepted_{0};
	std::thread thread_;
	std::mutex mutex_;
	std::string last_headers_;
	std::string last_body_;

	bool sendAll(int fd, const char *data, size_t size) {
		size_t offset = 0;
		while (offset < size && !stop_.load()) {
			ssize_t written = ::send(fd, data + offset, size - offset, MSG_NOSIGNAL);
			if (written < 0) {
				if (errno == EINTR) {
					continue;
				}
				return false;
			}
			if (written == 0) {
				return false;
			}
			offset += static_cast<size_t>(written);
		}
		return offset == size && !stop_.load();
	}

	bool readRequest(int fd, std::string &headers, std::string &body) {
		std::string data;
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		while (data.find("\r\n\r\n") == std::string::npos) {
			if (stop_.load() || std::chrono::steady_clock::now() >= deadline) {
				return false;
			}
			struct pollfd pfd{fd, POLLIN, 0};
			int ready = ::poll(&pfd, 1, 50);
			if (ready <= 0) {
				continue;
			}
			char buffer[4096];
			ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
			if (count <= 0) {
				return false;
			}
			data.append(buffer, static_cast<size_t>(count));
			if (data.size() > 1024 * 1024) {
				return false;
			}
		}
		size_t header_end = data.find("\r\n\r\n");
		headers = data.substr(0, header_end);
		body = data.substr(header_end + 4);

		std::string lowered = headers;
		for (char &c : lowered) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		size_t content_length = 0;
		size_t position = lowered.find("\r\ncontent-length:");
		if (position != std::string::npos) {
			position += std::strlen("\r\ncontent-length:");
			while (position < lowered.size() && lowered[position] == ' ') {
				++position;
			}
			while (position < lowered.size() && lowered[position] >= '0' &&
			       lowered[position] <= '9') {
				content_length = content_length * 10 +
					static_cast<size_t>(lowered[position] - '0');
				++position;
			}
		}
		while (body.size() < content_length) {
			if (stop_.load() || std::chrono::steady_clock::now() >= deadline) {
				return false;
			}
			struct pollfd pfd{fd, POLLIN, 0};
			int ready = ::poll(&pfd, 1, 50);
			if (ready <= 0) {
				continue;
			}
			char buffer[4096];
			ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
			if (count <= 0) {
				return false;
			}
			body.append(buffer, static_cast<size_t>(count));
		}
		if (body.size() > content_length) {
			body.resize(content_length);
		}
		return true;
	}

	bool sendResponse(int fd, int status, const char *reason, const std::string &body,
	                  const std::string &extra_headers = {}) {
		std::string response = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
		response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
		response += "Connection: close\r\n";
		response += extra_headers;
		response += "\r\n";
		response += body;
		return sendAll(fd, response.data(), response.size());
	}

	void handle(int fd) {
		struct timeval timeout{2, 0};
		::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
		std::string headers;
		std::string body;
		if (!readRequest(fd, headers, body)) {
			return;
		}
		{
			std::lock_guard<std::mutex> lock(mutex_);
			last_headers_ = headers;
			last_body_ = body;
		}

		std::string path = "/";
		size_t line_end = headers.find("\r\n");
		std::string request_line = headers.substr(0, line_end);
		size_t first_space = request_line.find(' ');
		if (first_space != std::string::npos) {
			size_t second_space = request_line.find(' ', first_space + 1);
			if (second_space != std::string::npos) {
				path = request_line.substr(first_space + 1, second_space - first_space - 1);
			}
		}

		if (path == "/404") {
			sendResponse(fd, 404, "Not Found", "missing");
		} else if (path == "/500") {
			sendResponse(fd, 500, "Internal Server Error", "boom");
		} else if (path == "/redirect") {
			sendResponse(fd, 302, "Found", "", "Location: /ok\r\n");
		} else if (path == "/redirect2") {
			sendResponse(fd, 302, "Found", "", "Location: /redirect\r\n");
		} else if (path == "/hang") {
			while (!stop_.load()) {
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			}
		} else if (headers.rfind("POST ", 0) == 0) {
			sendResponse(fd, 200, "OK", "posted");
		} else {
			sendResponse(fd, 200, "OK", "hello");
		}
	}

	void run() {
		while (!stop_.load()) {
			struct pollfd pfd{listen_fd_, POLLIN, 0};
			int ready = ::poll(&pfd, 1, 50);
			if (ready <= 0) {
				continue;
			}
			int client = ::accept(listen_fd_, nullptr, nullptr);
			if (client < 0) {
				continue;
			}
			++accepted_;
			handle(client);
			::close(client);
		}
	}
};

bool publicIPv4(const char *text) {
	struct sockaddr_in address{};
	address.sin_family = AF_INET;
	assert(::inet_pton(AF_INET, text, &address.sin_addr) == 1);
	return is_public_sockaddr(reinterpret_cast<const struct sockaddr *>(&address));
}

bool publicIPv6(const char *text) {
	struct sockaddr_in6 address{};
	address.sin6_family = AF_INET6;
	assert(::inet_pton(AF_INET6, text, &address.sin6_addr) == 1);
	return is_public_sockaddr(reinterpret_cast<const struct sockaddr *>(&address));
}

void testSsrfAddressPolicy() {
	assert(!publicIPv4("0.0.0.0"));
	assert(!publicIPv4("10.0.0.1"));
	assert(!publicIPv4("100.64.0.1"));
	assert(!publicIPv4("127.0.0.1"));
	assert(!publicIPv4("169.254.169.254"));
	assert(!publicIPv4("172.16.0.1"));
	assert(!publicIPv4("192.168.1.1"));
	assert(!publicIPv4("224.0.0.1"));
	assert(!publicIPv4("255.255.255.255"));
	assert(publicIPv4("1.1.1.1"));
	assert(publicIPv4("8.8.8.8"));
	assert(publicIPv4("172.32.0.1"));
	assert(!publicIPv6("::"));
	assert(!publicIPv6("::1"));
	assert(!publicIPv6("::ffff:127.0.0.1"));
	assert(!publicIPv6("::ffff:10.0.0.1"));
	assert(!publicIPv6("fc00::1"));
	assert(!publicIPv6("fe80::1"));
	assert(!publicIPv6("ff02::1"));
	assert(!publicIPv6("2001:db8::1"));
	assert(!publicIPv6("3fff::1"));
	assert(!publicIPv6("2001:10::1"));
	assert(!publicIPv6("2001:2f::1"));
	assert(!publicIPv6("::8.8.8.8"));
	assert(!publicIPv6("64:ff9b::7f00:1"));
	assert(publicIPv6("::ffff:8.8.8.8"));
	assert(publicIPv6("2001:4860:4860::8888"));
	assert(publicIPv6("2606:4700:4700::1111"));
	assert(!publicIPv6("4000::1"));
}

void testHttpAndSecurity() {
	testSsrfAddressPolicy();
	{
		MiniHttpServer server;
		HttpClient blocked;
		FetchResult result = blocked.get(server.baseUrl() + "/ok");
		assert(!result.ok);
		assert(result.error.find("blocked") != std::string::npos);
		assert(server.acceptedCount() == 0);

		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);
		client.setUserAgent("BareTest/1.0");

		FetchResult ok = client.get(server.baseUrl() + "/ok");
		assert(ok.ok);
		assert(ok.status_code == 200);
		assert(ok.html == "hello");
		assert(server.lastHeaders().find("User-Agent: BareTest/1.0") !=
		       std::string::npos);

		client.setMaxResponseBytes(4);
		FetchResult too_large = client.get(server.baseUrl() + "/ok");
		assert(!too_large.ok);
		assert(too_large.error == "response too large");
		client.setMaxResponseBytes(5);
		FetchResult exact_size = client.get(server.baseUrl() + "/ok");
		assert(exact_size.ok);
		assert(exact_size.html == "hello");
		client.setMaxResponseBytes(32 * 1024 * 1024);

		FetchResult not_found = client.get(server.baseUrl() + "/404");
		assert(!not_found.ok);
		assert(not_found.status_code == 404);
		assert(not_found.error == "HTTP 404");

		FetchResult server_error = client.get(server.baseUrl() + "/500");
		assert(!server_error.ok);
		assert(server_error.status_code == 500);
		assert(server_error.error == "HTTP 500");

		client.setMaxRedirects(0);
		FetchResult no_redirect = client.get(server.baseUrl() + "/redirect");
		assert(!no_redirect.ok);
		assert(no_redirect.status_code == 302);
		assert(no_redirect.error == "HTTP 302");

		client.setMaxRedirects(1);
		FetchResult redirected = client.get(server.baseUrl() + "/redirect");
		assert(redirected.ok);
		assert(redirected.status_code == 200);
		assert(redirected.html == "hello");
		FetchResult too_many_redirects = client.get(server.baseUrl() + "/redirect2");
		assert(!too_many_redirects.ok);
		assert(too_many_redirects.error.find("redirect") != std::string::npos);

		client.setMaxRedirects(2);
		FetchResult chained = client.get(server.baseUrl() + "/redirect2");
		assert(chained.ok);
		assert(chained.html == "hello");

		FetchResult posted = client.post(server.baseUrl() + "/post", "a=b&c=d",
		                                 "application/x-www-form-urlencoded");
		assert(posted.ok);
		assert(posted.html == "posted");
		assert(server.lastHeaders().find("Content-Type: application/x-www-form-urlencoded") !=
		       std::string::npos);
		assert(server.lastBody() == "a=b&c=d");

		FetchResult multipart = client.post(server.baseUrl() + "/post", "--x\r\nbody",
		                                    "multipart/form-data; boundary=x");
		assert(multipart.ok);
		assert(server.lastHeaders().find("Content-Type: multipart/form-data; boundary=x") !=
		       std::string::npos);
		assert(server.lastBody() == "--x\r\nbody");
	}
	{
		MiniHttpServer server;
		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(1, 1);
		auto start = std::chrono::steady_clock::now();
		FetchResult timed_out = client.get(server.baseUrl() + "/hang");
		auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - start);
		assert(!timed_out.ok);
		assert(timed_out.error.find("Timeout") != std::string::npos);
		assert(elapsed.count() < 5000);
	}
	{
		MiniHttpServer server;
		std::string dir = tempPath("http_download");
		std::error_code ec;
		std::filesystem::remove_all(dir, ec);
		std::filesystem::create_directories(dir);

		DownloadResult blocked = download_url(server.baseUrl() + "/ok", dir + "/blocked");
		assert(!blocked.ok);
		assert(blocked.error.find("blocked") != std::string::npos);

		DownloadOptions options;
		options.allow_private_addresses = true;
		options.connect_timeout_seconds = 1;
		options.low_speed_time_seconds = 1;
		options.user_agent = "BareDownload/2.0";

		DownloadResult not_found = download_url(server.baseUrl() + "/404",
		                                        dir + "/missing.txt", "auto", options);
		assert(!not_found.ok);
		assert(not_found.error == "HTTP 404");
		assert(!std::filesystem::exists(dir + "/missing.txt"));

		DownloadResult server_error = download_url(server.baseUrl() + "/500",
		                                           dir + "/error.txt", "auto", options);
		assert(!server_error.ok);
		assert(server_error.error == "HTTP 500");
		assert(!std::filesystem::exists(dir + "/error.txt"));

		DownloadResult saved = download_url(server.baseUrl() + "/ok",
		                                    dir + "/ok.txt", "auto", options);
		assert(saved.ok);
		assert(readAll(saved.path) == "hello");
		assert(server.lastHeaders().find("User-Agent: BareDownload/2.0") !=
		       std::string::npos);

		options.max_redirects = 0;
		DownloadResult no_redirect = download_url(server.baseUrl() + "/redirect",
		                                          dir + "/no_redirect.txt", "auto", options);
		assert(!no_redirect.ok);
		assert(no_redirect.error == "HTTP 302");
		assert(!std::filesystem::exists(dir + "/no_redirect.txt"));

		options.max_redirects = 1;
		DownloadResult too_many_redirects = download_url(
			server.baseUrl() + "/redirect2", dir + "/chain.txt", "auto", options);
		assert(!too_many_redirects.ok);
		assert(too_many_redirects.error.find("redirect") != std::string::npos);
		assert(!std::filesystem::exists(dir + "/chain.txt"));

		options.max_redirects = 2;
		DownloadResult followed = download_url(server.baseUrl() + "/redirect2",
		                                       dir + "/followed.txt", "auto", options);
		assert(followed.ok);
		assert(readAll(followed.path) == "hello");

		int count = 0;
		for (const auto &entry : std::filesystem::directory_iterator(dir)) {
			assert(entry.path().filename().string().find(".part") == std::string::npos);
			assert(entry.path().filename().string().find(".tmp") == std::string::npos);
			++count;
		}
		assert(count == 2);
		std::filesystem::remove_all(dir, ec);
	}
	{
		MiniHttpServer server;
		std::string dir = tempPath("http_download_hang");
		std::error_code ec;
		std::filesystem::remove_all(dir, ec);
		std::filesystem::create_directories(dir);
		DownloadOptions options;
		options.allow_private_addresses = true;
		options.connect_timeout_seconds = 1;
		options.low_speed_time_seconds = 1;
		auto start = std::chrono::steady_clock::now();
		DownloadResult timed_out = download_url(server.baseUrl() + "/hang",
		                                        dir + "/out.bin", "auto", options);
		auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - start);
		assert(!timed_out.ok);
		assert(timed_out.error.find("Timeout") != std::string::npos ||
		       timed_out.error.find("timed out") != std::string::npos ||
		       timed_out.error.find("Operation too slow") != std::string::npos);
		assert(elapsed.count() < 5000);
		assert(!std::filesystem::exists(dir + "/out.bin"));
		for (const auto &entry : std::filesystem::directory_iterator(dir)) {
			(void)entry;
			assert(false);
		}
		std::filesystem::remove_all(dir, ec);
	}
}

void testPersistence() {
	std::string base = tempPath("persist_test");
	std::string state = base + "/state";
	std::string config = base + "/config";
	std::error_code ec;
	std::filesystem::remove_all(base, ec);
	std::filesystem::create_directories(base);
	::setenv("XDG_STATE_HOME", state.c_str(), 1);
	::setenv("XDG_CONFIG_HOME", config.c_str(), 1);
	::setenv("HOME", (base + "/home").c_str(), 1);

	{
		Bookmarks b;
		assert(b.add("https://example.com/a"));
		assert(!b.add("https://example.com/a"));
		assert(b.add("https://example.com/b"));
		std::string path = state + "/bare/bookmarks";
		assert(std::filesystem::exists(path));
		assert(!std::filesystem::exists(config + "/bare/bookmarks"));
		assert(readAll(path) == "https://example.com/a\nhttps://example.com/b\n");
		assert(b.remove(0));
		assert(readAll(path) == "https://example.com/b\n");
		for (const auto &entry : std::filesystem::directory_iterator(state + "/bare")) {
			assert(entry.path().filename().string().find(".tmp") == std::string::npos);
		}
	}
	{
		History h(3);
		assert(h.add("https://one/"));
		h.add("https://two/");
		h.add("https://one/");
		h.add("https://three/");
		h.add("https://four/");
		std::string path = state + "/bare/history";
		assert(readAll(path) == "https://four/\nhttps://three/\nhttps://one/\n");
		h.setLimit(2);
		assert(readAll(path) == "https://four/\nhttps://three/\n");
		assert(h.remove(0));
		assert(readAll(path) == "https://three/\n");
		History loaded(10);
		assert(loaded.items().size() == 1 && loaded.items()[0] == "https://three/");
	}
	{
		std::string path = state + "/bare/history";
		std::string before = readAll(path);
		History quiet(10, false);
		assert(quiet.add("https://private/"));
		assert(readAll(path) == before);
		assert(std::find(quiet.items().begin(), quiet.items().end(), "https://private/") ==
		       quiet.items().end());
		quiet.setEnabled(true);
		assert(quiet.add("https://recorded/"));
		assert(readAll(path).find("https://recorded/") != std::string::npos);
	}
	::unsetenv("XDG_STATE_HOME");
	{
		Bookmarks b;
		b.add("https://home/");
		assert(std::filesystem::exists(base + "/home/.local/state/bare/bookmarks"));
	}
	{
		std::string cfg_path = config + "/bare/config";
		std::filesystem::create_directories(config + "/bare", ec);
		{
			std::ofstream out(cfg_path);
			out << "homepage=https://h/\nhistory_limit=42junk\nhttp_version=1.1\n";
		}
		Config c;
		assert(c.history_limit == 500);
		assert(c.homepage == "https://h/");
		assert(c.http_version == "1.1");
		assert(c.save_history);
		c.history_limit = 7;
		c.save_history = false;
		assert(c.save());
		std::string saved = readAll(cfg_path);
		assert(saved.find("history_limit=7\n") != std::string::npos);
		assert(saved.find("save_history=0\n") != std::string::npos);
		assert(saved.find("http_version=1.1\n") != std::string::npos);
		Config reloaded;
		assert(reloaded.history_limit == 7);
		assert(!reloaded.save_history);
		{
			std::ofstream out(cfg_path);
			out << "save_history=off\n";
		}
		Config off_config;
		assert(!off_config.save_history);
		{
			std::ofstream out(cfg_path);
			out << "save_history=on\n";
		}
		Config on_config;
		assert(on_config.save_history);

		{
			std::ofstream out(cfg_path);
			out << "user_agent=\n"
			    << "connect_timeout=0\n"
			    << "transfer_timeout=999999\n"
			    << "max_response_mb=nope\n"
			    << "max_redirects=101\n"
			    << "allow_private_addresses=maybe\n"
			    << "theme=neon\n"
			    << "underline_links=maybe\n"
			    << "status_hints=maybe\n"
			    << "tab_width=17\n"
			    << "page_width=1001\n";
		}
		Config invalid_config;
		assert(invalid_config.user_agent == "BareBrowser/0.2 (contact@example.com)");
		assert(invalid_config.connect_timeout == 10);
		assert(invalid_config.transfer_timeout == 30);
		assert(invalid_config.max_response_mb == 32);
		assert(invalid_config.max_redirects == 5);
		assert(!invalid_config.allow_private_addresses);
		assert(invalid_config.theme == "default");
		assert(invalid_config.underline_links);
		assert(invalid_config.status_hints);
		assert(invalid_config.tab_width == 4);
		assert(invalid_config.page_width == 0);

		assert(valid_theme("default"));
		assert(valid_theme("mono"));
		assert(valid_theme("green"));
		assert(valid_theme("amber"));
		assert(valid_theme("ocean"));
		assert(!valid_theme("neon"));

		{
			std::ofstream out(cfg_path);
			out << "user_agent=CustomUA/9\n"
			    << "connect_timeout=4\n"
			    << "transfer_timeout=90\n"
			    << "max_response_mb=64\n"
			    << "max_redirects=0\n"
			    << "allow_private_addresses=yes\n"
			    << "theme=amber\n"
			    << "underline_links=off\n"
			    << "status_hints=false\n"
			    << "tab_width=8\n"
			    << "page_width=80\n";
		}
		Config loaded_new;
		assert(loaded_new.user_agent == "CustomUA/9");
		assert(loaded_new.connect_timeout == 4);
		assert(loaded_new.transfer_timeout == 90);
		assert(loaded_new.max_response_mb == 64);
		assert(loaded_new.max_redirects == 0);
		assert(loaded_new.allow_private_addresses);
		assert(loaded_new.theme == "amber");
		assert(!loaded_new.underline_links);
		assert(!loaded_new.status_hints);
		assert(loaded_new.tab_width == 8);
		assert(loaded_new.page_width == 80);

		loaded_new.theme = "ocean";
		loaded_new.max_redirects = 9;
		loaded_new.allow_private_addresses = false;
		assert(loaded_new.save());
		std::string full_saved = readAll(cfg_path);
		assert(full_saved.find("user_agent=CustomUA/9\n") != std::string::npos);
		assert(full_saved.find("connect_timeout=4\n") != std::string::npos);
		assert(full_saved.find("transfer_timeout=90\n") != std::string::npos);
		assert(full_saved.find("max_response_mb=64\n") != std::string::npos);
		assert(full_saved.find("max_redirects=9\n") != std::string::npos);
		assert(full_saved.find("allow_private_addresses=0\n") != std::string::npos);
		assert(full_saved.find("theme=ocean\n") != std::string::npos);
		assert(full_saved.find("underline_links=0\n") != std::string::npos);
		assert(full_saved.find("status_hints=0\n") != std::string::npos);
		assert(full_saved.find("tab_width=8\n") != std::string::npos);
		assert(full_saved.find("page_width=80\n") != std::string::npos);
	}
	{
		std::string cfg_dir = config + "/bare";
		std::string cfg_path = cfg_dir + "/config";
		std::string before = readAll(cfg_path);
		if (::geteuid() != 0) {
			assert(::chmod(cfg_dir.c_str(), 0555) == 0);
			Config bad;
			bad.homepage = "https://new/";
			assert(!bad.save());
			assert(readAll(cfg_path) == before);
			for (const auto &entry : std::filesystem::directory_iterator(cfg_dir)) {
				assert(entry.path().filename().string().find(".tmp") == std::string::npos);
			}
			assert(::chmod(cfg_dir.c_str(), 0755) == 0);
		}
	}
	{
		std::string blocker = base + "/blocker";
		{
			std::ofstream out(blocker);
			out << "x";
		}
		::setenv("XDG_CONFIG_HOME", blocker.c_str(), 1);
		Config bad;
		bad.homepage = "https://new/";
		assert(!bad.save());
	}
	{
		std::string state2 = base + "/state2";
		std::filesystem::create_directories(state2 + "/bare");
		::setenv("XDG_STATE_HOME", state2.c_str(), 1);

		Bookmarks b;
		assert(b.add("https://keep1/"));
		assert(b.add("https://keep2/"));
		std::filesystem::path bookmark_path = std::filesystem::path(state2) / "bare" / "bookmarks";
		std::filesystem::remove(bookmark_path);
		std::filesystem::create_directory(bookmark_path);
		assert(!b.add("https://new/"));
		assert(b.items().size() == 2 && b.items()[0] == "https://keep1/" &&
		       b.items()[1] == "https://keep2/");
		assert(!b.lastError().empty());
		assert(!b.remove(0));
		assert(b.items().size() == 2 && b.items()[0] == "https://keep1/" &&
		       b.items()[1] == "https://keep2/");
		assert(!b.lastError().empty());

		History h(10);
		assert(h.add("https://h1/"));
		assert(h.add("https://h2/"));
		std::filesystem::path history_path = std::filesystem::path(state2) / "bare" / "history";
		std::filesystem::remove(history_path);
		std::filesystem::create_directory(history_path);
		assert(!h.add("https://new/"));
		assert(h.items().size() == 2 && h.items()[0] == "https://h2/" &&
		       h.items()[1] == "https://h1/");
		assert(!h.lastError().empty());
		assert(!h.remove(0));
		assert(h.items().size() == 2 && h.items()[0] == "https://h2/" &&
		       h.items()[1] == "https://h1/");
		assert(!h.setLimit(1));
		assert(h.items().size() == 2);
		assert(!h.lastError().empty());
		std::filesystem::remove(history_path);
		assert(h.setLimit(1));
		assert(h.items().size() == 1 && h.items()[0] == "https://h2/");
	}
	std::filesystem::remove_all(base, ec);
}

} // namespace

int main() {
	assert(valid_http_version("auto"));
	assert(valid_http_version("1.1"));
	assert(!valid_http_version("2.0"));
	testParserAndForms();
	testFormsAdvanced();
	testUrl();
	testTuiText();
	testFileIo();
	testDownload();
	testHttpAndSecurity();
	testPersistence();
	std::printf("regression tests ok\n");
	return 0;
}
