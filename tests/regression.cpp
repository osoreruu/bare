#undef NDEBUG
#include "bookmarks.h"
#include "charset.h"
#include "config.h"
#include "content.h"
#include "download.h"
#include "file_io.h"
#include "forms.h"
#include "history.h"
#include "http.h"
#include "parser.h"
#include "parser_helpers.h"
#include "tui_text.h"
#include "tor.h"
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
#include <functional>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <netinet/in.h>
#include <openssl/ssl.h>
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

void writeTextFile(const std::string &path, const std::string &data);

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
	assert(url_scheme("GEMINI://host/x") == "gemini");
	assert(url_encode_component("a b/c") == "a%20b%2Fc");
	assert(url_encode_component("a b/c", true) == "a%20b/c");
	assert(url_decode("a%20b%2Fc%zz") == "a b/c%zz");
	assert(resolve_url("gemini://host:1965/dir/page", "next") ==
	       "gemini://host:1965/dir/next");
	assert(resolve_url("smb://user@host/share/file", "../other") ==
	       "smb://user@host/other");
	assert(is_onion_url("http://abcdef.onion/"));
	assert(is_onion_url("https://ABCDEF.ONION./path"));
	assert(is_onion_url("http://user@abcdef.onion:8080/x"));
	assert(!is_onion_url("http://abcdef.onion.example.com/"));
	assert(!is_onion_url("http://example.com/abcdef.onion"));
	assert(!is_onion_url("http://onion/"));
	assert(!is_onion_url("http://.onion/"));
	assert(tor_url_to_http("tor://abcdef.onion/path") == "http://abcdef.onion/path");
	assert(tor_url_to_http("http://example.com/") == "http://example.com/");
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
	std::string base = tempPath("dl_regression_base");
	std::filesystem::remove_all(base, ec);
	std::filesystem::create_directories(base);
	std::filesystem::create_directories(dir);
	writeTextFile(base + "/source.txt", "local file\n");
	DownloadResult file_ok = download_url("file://" + base + "/source.txt",
	                                      dir + "/out.txt", "auto");
	assert(file_ok.ok);
	assert(readAll(file_ok.path) == "local file\n");
	DownloadOptions disabled_download_options;
	disabled_download_options.protocols.file = false;
	DownloadResult disabled_file = download_url(
		"file://" + base + "/source.txt", dir + "/disabled.txt", "auto",
		disabled_download_options);
	assert(!disabled_file.ok);
	assert(disabled_file.error == "protocol disabled: file");
	assert(!std::filesystem::exists(dir + "/disabled.txt"));
	DownloadResult file_dir = download_url("file://" + base, dir + "/dirout", "auto");
	assert(!file_dir.ok);
	assert(file_dir.error.find("directory") != std::string::npos);
	assert(!std::filesystem::exists(dir + "/dirout"));
	DownloadResult file_missing = download_url("file://" + base + "/missing",
	                                           dir + "/missing.txt", "auto");
	assert(!file_missing.ok);
	assert(file_missing.error.find("not found") != std::string::npos);
	assert(!std::filesystem::exists(dir + "/missing.txt"));
	DownloadResult unsupported = download_url("dict://127.0.0.1:1/x",
	                                          dir + "/unsupported");
	assert(!unsupported.ok);
	assert(!unsupported.error.empty());
	assert(!std::filesystem::exists(dir + "/unsupported"));
	int count = 0;
	for (const auto &entry : std::filesystem::directory_iterator(dir)) {
		assert(entry.path().filename().string().find(".part") == std::string::npos);
		++count;
	}
	assert(count == 1);
	std::filesystem::remove_all(base, ec);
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

void writeTextFile(const std::string &path, const std::string &data) {
	std::ofstream output(path, std::ios::binary);
	output.write(data.data(), static_cast<std::streamsize>(data.size()));
	assert(output.good());
}

bool sendAllFd(int fd, const std::string &data) {
	size_t offset = 0;
	while (offset < data.size()) {
		ssize_t written = ::send(fd, data.data() + offset, data.size() - offset,
		                         MSG_NOSIGNAL);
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
	return true;
}

class MiniTcpServer {
public:
	explicit MiniTcpServer(std::function<void(int)> handler)
		: handler_(std::move(handler)) {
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

	~MiniTcpServer() {
		stop_.store(true);
		if (thread_.joinable()) {
			thread_.join();
		}
		if (listen_fd_ >= 0) {
			::close(listen_fd_);
		}
	}

	int port() const {
		return port_;
	}

	int acceptedCount() const {
		return accepted_.load();
	}

private:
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
			struct timeval timeout{2, 0};
			::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
			::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
			handler_(client);
			::close(client);
		}
	}

	std::function<void(int)> handler_;
	int listen_fd_ = -1;
	int port_ = 0;
	std::atomic<bool> stop_{false};
	std::atomic<int> accepted_{0};
	std::thread thread_;
};

std::string readSocketUntil(int fd, char delimiter, size_t limit = 65536) {
	std::string result;
	while (result.find(delimiter) == std::string::npos && result.size() < limit) {
		char buffer[1024];
		ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
		if (count <= 0) {
			break;
		}
		result.append(buffer, static_cast<size_t>(count));
	}
	return result;
}

class MiniSocks5Server {
public:
	MiniSocks5Server() {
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

	~MiniSocks5Server() {
		stop_.store(true);
		if (thread_.joinable()) {
			thread_.join();
		}
		if (listen_fd_ >= 0) {
			::close(listen_fd_);
		}
	}

	int port() const {
		return port_;
	}

	int acceptedCount() const {
		return accepted_.load();
	}

	std::pair<std::string, int> lastTarget() {
		std::lock_guard<std::mutex> lock(mutex_);
		return {last_host_, last_port_};
	}

private:
	bool recvExact(int fd, unsigned char *buffer, size_t length) {
		size_t offset = 0;
		while (offset < length) {
			ssize_t count = ::recv(fd, buffer + offset, length - offset, 0);
			if (count < 0 && errno == EINTR) {
				continue;
			}
			if (count <= 0) {
				return false;
			}
			offset += static_cast<size_t>(count);
		}
		return true;
	}

	void handle(int fd) {
		struct timeval timeout{2, 0};
		::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
		unsigned char greeting[2];
		if (!recvExact(fd, greeting, 2) || greeting[0] != 5) {
			return;
		}
		std::vector<unsigned char> methods(greeting[1]);
		if (!methods.empty() && !recvExact(fd, methods.data(), methods.size())) {
			return;
		}
		const unsigned char greeting_reply[2] = {5, 0};
		if (!sendAllFd(fd, std::string(reinterpret_cast<const char *>(greeting_reply), 2))) {
			return;
		}
		unsigned char request[4];
		if (!recvExact(fd, request, 4) || request[0] != 5 || request[1] != 1) {
			return;
		}
		std::string host;
		if (request[3] == 1) {
			unsigned char ip[4];
			if (!recvExact(fd, ip, 4)) {
				return;
			}
			host = std::to_string(ip[0]) + "." + std::to_string(ip[1]) + "." +
			       std::to_string(ip[2]) + "." + std::to_string(ip[3]);
		} else if (request[3] == 3) {
			unsigned char length = 0;
			if (!recvExact(fd, &length, 1) || length == 0) {
				return;
			}
			host.resize(length);
			if (!recvExact(fd, reinterpret_cast<unsigned char *>(host.data()), length)) {
				return;
			}
		} else {
			return;
		}
		unsigned char port_bytes[2];
		if (!recvExact(fd, port_bytes, 2)) {
			return;
		}
		int destination_port = static_cast<int>(port_bytes[0]) * 256 + port_bytes[1];
		{
			std::lock_guard<std::mutex> lock(mutex_);
			last_host_ = host;
			last_port_ = destination_port;
		}
		const unsigned char connect_reply[10] = {5, 0, 0, 1, 0, 0, 0, 0, 0, 0};
		if (!sendAllFd(fd, std::string(reinterpret_cast<const char *>(connect_reply), 10))) {
			return;
		}
		char buffer[4096];
		ssize_t received = ::recv(fd, buffer, sizeof(buffer), 0);
		if (received <= 0) {
			return;
		}
		const std::string response =
			"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello";
		sendAllFd(fd, response);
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

	int listen_fd_ = -1;
	int port_ = 0;
	std::atomic<bool> stop_{false};
	std::atomic<int> accepted_{0};
	std::thread thread_;
	std::mutex mutex_;
	std::string last_host_;
	int last_port_ = 0;
};

std::string decodePercentText(const std::string &text) {
	std::string result;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '%' && i + 2 < text.size()) {
			auto digit = [](char c) -> int {
				if (c >= '0' && c <= '9') return c - '0';
				if (c >= 'a' && c <= 'f') return c - 'a' + 10;
				if (c >= 'A' && c <= 'F') return c - 'A' + 10;
				return -1;
			};
			int high = digit(text[i + 1]);
			int low = digit(text[i + 2]);
			if (high >= 0 && low >= 0) {
				result.push_back(static_cast<char>((high << 4) | low));
				i += 2;
				continue;
			}
		}
		result.push_back(text[i]);
	}
	return result;
}

class MiniGeminiServer {
public:
	MiniGeminiServer(const std::string &cert_path, const std::string &key_path) {
		ctx_ = SSL_CTX_new(TLS_server_method());
		assert(ctx_ != nullptr);
		assert(SSL_CTX_use_certificate_file(ctx_, cert_path.c_str(), SSL_FILETYPE_PEM) == 1);
		assert(SSL_CTX_use_PrivateKey_file(ctx_, key_path.c_str(), SSL_FILETYPE_PEM) == 1);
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

	~MiniGeminiServer() {
		stop_.store(true);
		if (thread_.joinable()) {
			thread_.join();
		}
		if (listen_fd_ >= 0) {
			::close(listen_fd_);
		}
		if (ctx_ != nullptr) {
			SSL_CTX_free(ctx_);
		}
	}

	int port() const {
		return port_;
	}

	int acceptedCount() const {
		return accepted_.load();
	}

	std::string lastRequest() {
		std::lock_guard<std::mutex> lock(mutex_);
		return last_request_;
	}

private:
	void sendSsl(SSL *ssl, const std::string &data) {
		size_t offset = 0;
		while (offset < data.size()) {
			int written = SSL_write(ssl, data.data() + offset,
			                        static_cast<int>(data.size() - offset));
			if (written <= 0) {
				return;
			}
			offset += static_cast<size_t>(written);
		}
	}

	void handle(int fd) {
		SSL *ssl = SSL_new(ctx_);
		if (ssl == nullptr) {
			return;
		}
		SSL_set_fd(ssl, fd);
		if (SSL_accept(ssl) != 1) {
			SSL_free(ssl);
			return;
		}
		std::string request;
		while (request.find('\n') == std::string::npos && request.size() < 4096) {
			char buffer[1024];
			int count = SSL_read(ssl, buffer, sizeof(buffer));
			if (count <= 0) {
				break;
			}
			request.append(buffer, static_cast<size_t>(count));
		}
		{
			std::lock_guard<std::mutex> lock(mutex_);
			last_request_ = request;
		}
		std::string line = request.substr(0, request.find('\n'));
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		std::string path = "/";
		size_t scheme = line.find("://");
		if (scheme != std::string::npos) {
			size_t slash = line.find('/', scheme + 3);
			if (slash != std::string::npos) {
				path = line.substr(slash);
			}
		}
		std::string response;
		if (path.rfind("/hello", 0) == 0) {
			response = "20 text/gemini\r\n# Gemini Hello\n=> /next Next page\n";
		} else if (path.rfind("/next", 0) == 0) {
			response = "20 text/plain\r\nplain gemini\n";
		} else if (path.rfind("/redirect", 0) == 0) {
			response = "30 /hello\r\n";
		} else if (path.rfind("/loop", 0) == 0) {
			response = "30 /loop\r\n";
		} else if (path.rfind("/input", 0) == 0) {
			size_t question = path.find('?');
			if (question == std::string::npos) {
				response = "10 Enter name\r\n";
			} else {
				response = "20 text/plain\r\nHello " +
				           decodePercentText(path.substr(question + 1)) + "\r\n";
			}
		} else if (path.rfind("/secret", 0) == 0) {
			response = "11 Password\r\n";
		} else if (path.rfind("/error", 0) == 0) {
			response = "51 Not found\r\n";
		} else if (path.rfind("/large", 0) == 0) {
			response = "20 text/plain\r\n123456";
		} else if (path.rfind("/slow", 0) == 0) {
			sendSsl(ssl, "20 text/plain\r\n");
			for (int i = 0; i < 5; ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(250));
				sendSsl(ssl, "x");
			}
			SSL_free(ssl);
			return;
		} else if (path.rfind("/binary", 0) == 0) {
			std::string body("\x89PNG\r\n\x1a\n\0\0", 10);
			response = "20 image/png\r\n" + body;
		} else {
			response = "20 text/plain\r\nfallback\r\n";
		}
		sendSsl(ssl, response);
		SSL_free(ssl);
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
			struct timeval timeout{2, 0};
			::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
			::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
			handle(client);
			::close(client);
		}
	}

	SSL_CTX *ctx_ = nullptr;
	int listen_fd_ = -1;
	int port_ = 0;
	std::atomic<bool> stop_{false};
	std::atomic<int> accepted_{0};
	std::thread thread_;
	std::mutex mutex_;
	std::string last_request_;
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

void testContentRendering() {
	Document gem = document_from_response(
		"# Heading\n=> /next Next page\n* item\n```\n<code> & stuff\n```\n",
		"text/gemini", "gemini://example.com/dir/page");
	assert(gem.text.find("Heading") != std::string::npos);
	assert(gem.text.find("Next page") != std::string::npos);
	assert(gem.text.find("<code> & stuff") != std::string::npos);
	bool gem_link = false;
	for (const Link &link : gem.links) {
		if (link.href == "/next") {
			gem_link = true;
		}
	}
	assert(gem_link);

	Document plain = document_from_response("a < b & c", "text/plain",
	                                        "https://example.com/note.txt");
	assert(plain.text.find("a < b & c") != std::string::npos);

	Document binary = document_from_response(std::string("PNG\0data", 8),
	                                         "image/png",
	                                         "https://example.com/image.png");
	assert(binary.text.find("Unsupported content") != std::string::npos);
	assert(binary.text.find("image/png") != std::string::npos);

	Document spartan = document_from_response("# Spartan\n=: /submit Send\n",
	                                          "text/gemini",
	                                          "spartan://example.com/");
	assert(spartan.text.find("Spartan") != std::string::npos);
	bool spartan_link = false;
	for (const Link &link : spartan.links) {
		if (link.href == "/submit") {
			spartan_link = true;
		}
	}
	assert(spartan_link);

	Document gopher = document_from_response(
		"1Subdir\t/subdir\t127.0.0.1\t70\r\n"
		"0Text\t/txt\t127.0.0.1\t70\r\n"
		"iInfo\tfake\t(NULL)\t0\r\n.\r\n",
		"", "gopher://127.0.0.1/1");
	assert(gopher.text.find("Subdir") != std::string::npos);
	assert(gopher.text.find("Text") != std::string::npos);
	assert(gopher.text.find("Info") != std::string::npos);
	bool gopher_dir = false;
	bool gopher_text = false;
	for (const Link &link : gopher.links) {
		if (link.href == "gopher://127.0.0.1/1/subdir") {
			gopher_dir = true;
		}
		if (link.href == "gopher://127.0.0.1/0/txt") {
			gopher_text = true;
		}
	}
	assert(gopher_dir && gopher_text);

	Document html = document_from_response("<h1>Hi</h1>", "Text/HTML; charset=utf-8",
	                                       "https://example.com/");
	assert(html.text.find("Hi") != std::string::npos);

	Document ftp_dos = document_from_response(
	    "1-x\n"
	    "12-29-26  12:00PM       <DIR>          dirname\n"
	    "12-29-26  12:00PM                 1234 file.txt\n",
	    "", "ftp://example.com/dir/");
	assert(ftp_dos.text.find("dirname") != std::string::npos);
	assert(ftp_dos.text.find("file.txt") != std::string::npos);
	bool ftp_dir = false;
	bool ftp_file = false;
	for (const Link &link : ftp_dos.links) {
		if (link.href == "ftp://example.com/dir/dirname/") {
			ftp_dir = true;
		}
		if (link.href == "ftp://example.com/dir/file.txt") {
			ftp_file = true;
		}
	}
	assert(ftp_dir && ftp_file);
	ContentOptions plain_listing;
	plain_listing.directory_listing = false;
	Document ftp_plain = document_from_response(
	    "12-29-26  12:00PM                 1234 file.txt\n",
	    "", "ftp://example.com/dir/", plain_listing);
	assert(ftp_plain.links.empty());
	assert(ftp_plain.text.find("file.txt") != std::string::npos);
}

void testCharsetDecoding() {
	std::string latin1 = "\xE9";
	std::string out = decode_response_body(latin1, "text/plain; charset=ISO-8859-1");
	assert(out == "\xC3\xA9");

	std::string cp1251_body = "<meta charset=\"windows-1251\">" +
	                            std::string("\xCF\xF0\xE8\xE2\xE5\xF2", 6);
	out = decode_response_body(cp1251_body, "");
	assert(out.find("\u041F\u0440\u0438\u0432\u0435\u0442") != std::string::npos);

	std::string utf16 = std::string("\xFF\xFE", 2) + std::string("H\0i\0", 4);
	out = decode_response_body(utf16, "");
	assert(out == "Hi");

	assert(decode_response_body("hello", "") == "hello");
	assert(decode_response_body("hello", "text/plain; charset=us-ascii") == "hello");

	std::string orig = "hello";
	assert(decode_response_body(orig, "text/plain; charset=bogus") == orig);

	std::string bin = std::string("P\0N", 3);
	assert(decode_response_body(bin, "") == bin);

	std::string html_latin1 = "<h1>" + std::string("\xC9", 1) + "</h1>";
	Document html_doc = document_from_response(
	    html_latin1, "text/html; charset=ISO-8859-1", "https://example.com/");
	assert(html_doc.text.find("\u00C9") != std::string::npos);
}

void testFileProtocol() {
	ProtocolSettings protocol_settings;
	assert(protocol_settings.allows("HTTP"));
	assert(protocol_settings.allows("FTP"));
	assert(protocol_settings.allows("SCP"));
	assert(protocol_settings.allows("GOPHERS"));
	assert(protocol_settings.allows("gemini"));
	assert(protocol_settings.allows("Spartan"));
	assert(protocol_settings.allows("finger"));
	assert(protocol_settings.allows("file"));
	assert(protocol_settings.allows("smb"));
	assert(protocol_settings.allows("unknown"));
	protocol_settings.ftp = false;
	protocol_settings.sftp = false;
	protocol_settings.gopher = false;
	protocol_settings.gemini = false;
	protocol_settings.spartan = false;
	protocol_settings.finger = false;
	protocol_settings.file = false;
	protocol_settings.smb = false;
	assert(!protocol_settings.allows("ftp"));
	assert(!protocol_settings.allows("FTPS"));
	assert(!protocol_settings.allows("scp"));
	assert(!protocol_settings.allows("GOPHER"));
	assert(!protocol_settings.allows("gemini"));
	assert(!protocol_settings.allows("spartan"));
	assert(!protocol_settings.allows("finger"));
	assert(!protocol_settings.allows("file"));
	assert(!protocol_settings.allows("smb"));
	assert(protocol_settings.allows("https"));
	assert(protocol_settings.allows("dict"));

	std::string dir = tempPath("file_protocol");
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir + "/sub");
	writeTextFile(dir + "/page.html",
	              "<h1>File Page</h1><a href='sub/other.txt'>Other</a>");
	writeTextFile(dir + "/doc.gmi", "# Doc\n=> /link Link\n");
	writeTextFile(dir + "/note.txt", "hello file\n");
	writeTextFile(dir + "/a b.txt", "space name\n");
	writeTextFile(dir + "/.hidden.txt", "hidden file\n");
	writeTextFile(dir + "/img.png", std::string("\x89PNG\r\n\x1a\n\0\0", 10));

	HttpClient client;
	FetchResult html = client.get("file://" + dir + "/page.html");
	assert(html.ok);
	assert(html.content_type.empty());
	assert(html.effective_url == "file://" + dir + "/page.html");
	Document html_doc = document_from_response(html.html, html.content_type,
	                                          html.effective_url);
	assert(html_doc.text.find("File Page") != std::string::npos);
	assert(!html_doc.links.empty());
	assert(html_doc.links[0].href == "sub/other.txt");

	FetchResult gmi = client.get("file://localhost" + dir + "/doc.gmi");
	assert(gmi.ok);
	Document gmi_doc = document_from_response(gmi.html, gmi.content_type,
	                                         gmi.effective_url);
	assert(gmi_doc.text.find("Doc") != std::string::npos);
	bool doc_link = false;
	for (const Link &link : gmi_doc.links) {
		if (link.href == "/link") {
			doc_link = true;
		}
	}
	assert(doc_link);

	FetchResult listing = client.get("file://" + dir + "/");
	assert(listing.ok);
	assert(listing.content_type == "text/html");
	assert(listing.html.find("a%20b.txt") != std::string::npos);
	assert(listing.html.find("sub/") != std::string::npos);
	assert(listing.html.find(".hidden.txt") != std::string::npos);
	Document listing_doc = document_from_response(listing.html, listing.content_type,
	                                             listing.effective_url);
	assert(listing_doc.text.find("a b.txt") != std::string::npos);
	assert(listing_doc.text.find("sub/") != std::string::npos);
	bool list_file_link = false;
	bool list_dir_link = false;
	for (const Link &link : listing_doc.links) {
		if (link.href == "file://" + dir + "/a%20b.txt") {
			list_file_link = true;
		}
		if (link.href == "file://" + dir + "/sub/") {
			list_dir_link = true;
		}
	}
	assert(list_file_link && list_dir_link);

	ProtocolSettings settings;
	settings.show_hidden_files = false;
	client.setProtocolSettings(settings);
	FetchResult hidden_listing = client.get("file://" + dir + "/");
	assert(hidden_listing.ok);
	assert(hidden_listing.html.find(".hidden.txt") == std::string::npos);
	assert(hidden_listing.html.find("sub/") != std::string::npos);

	settings = ProtocolSettings{};
	settings.directory_listing = false;
	client.setProtocolSettings(settings);
	FetchResult no_listing = client.get("file://" + dir + "/");
	assert(!no_listing.ok);
	assert(no_listing.error.find("directory") != std::string::npos);

	settings = ProtocolSettings{};
	settings.file = false;
	client.setProtocolSettings(settings);
	FetchResult disabled_file = client.get("file://" + dir + "/note.txt");
	assert(!disabled_file.ok);
	assert(disabled_file.error == "protocol disabled: file");
	settings = ProtocolSettings{};
	settings.gemini = false;
	client.setProtocolSettings(settings);
	FetchResult disabled_gemini = client.get("gemini://example.com/");
	assert(!disabled_gemini.ok);
	assert(disabled_gemini.error == "protocol disabled: gemini");
	settings = ProtocolSettings{};
	settings.smb = false;
	client.setProtocolSettings(settings);
	FetchResult disabled_smb = client.get("smb://127.0.0.1/share/file.txt");
	assert(!disabled_smb.ok);
	assert(disabled_smb.error == "protocol disabled: smb");
	client.setProtocolSettings(ProtocolSettings{});

	FetchResult decoded = client.get("file://" + dir + "/a%20b.txt");
	assert(decoded.ok);
	assert(decoded.html == "space name\n");

	FetchResult binary = client.get("file://" + dir + "/img.png");
	assert(binary.ok);
	Document binary_doc = document_from_response(binary.html, binary.content_type,
	                                            binary.effective_url);
	assert(binary_doc.text.find("Unsupported content") != std::string::npos);
	assert(binary_doc.text.find("image/png") != std::string::npos);

	FetchResult missing = client.get("file://" + dir + "/missing");
	assert(!missing.ok);
	assert(missing.error.find("file not found") != std::string::npos);

	FetchResult remote = client.get("file://example.com/tmp/x");
	assert(!remote.ok);
	assert(remote.error.find("local host") != std::string::npos);

	FetchResult bad_port = client.get("file://localhost:123/tmp/x");
	assert(!bad_port.ok);
	assert(bad_port.error.find("port") != std::string::npos);

	FetchResult bad_user = client.get("file://user@localhost/tmp/x");
	assert(!bad_user.ok);
	assert(bad_user.error.find("local host") != std::string::npos);

	FetchResult post = client.post("file://" + dir + "/note.txt", "x");
	assert(!post.ok);
	assert(post.error.find("POST is not supported") != std::string::npos);

	client.setMaxResponseBytes(4);
	FetchResult too_large = client.get("file://" + dir + "/note.txt");
	assert(!too_large.ok);
	assert(too_large.error == "response too large");
	client.setMaxResponseBytes(32 * 1024 * 1024);

	std::filesystem::remove_all(dir, ec);
}

const char *const gemini_test_cert = R"PEM(-----BEGIN CERTIFICATE-----
MIIBljCCATygAwIBAgIUSJomHgCMJQx2YBLd2o6py3bi27kwCgYIKoZIzj0EAwIw
GjEYMBYGA1UEAwwPYmFyZS10ZXN0LmxvY2FsMCAXDTI2MTIyOTEyNDU1NFoYDzIx
MjYxMjA1MTI0NTU0WjAaMRgwFgYDVQQDDA9iYXJlLXRlc3QubG9jYWwwWTATBgcq
hkjOPQIBBggqhkjOPQMBBwNCAARJQa4k3u/kj1P4KLKlPg4MVQPJXDWuEZiVufbO
dZYih5KRmpBHPagLAm6CO/usqU8mllC3Xv7spG8RXggQtdUJo14wXDAdBgNVHQ4E
FgQUL/Ep1Iji9hz36mo4vEa2KIVBtKYwGgYDVR0RBBMwEYIJbG9jYWxob3N0hwR/
AAABMA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0PAQH/BAQDAgKkMAoGCCqGSM49BAMC
A0gAMEUCIHkQ0zA82RMa2eZ37O3k2PuXOYLQCwAO/dGFAnks7KX3AiEAl29dGPA7
AKna/aqTV/S4E5gdDIpjxdduefrHj++1cbc=
-----END CERTIFICATE-----
)PEM";

const char *const gemini_test_key = R"PEM(-----BEGIN EC PRIVATE KEY-----
MHcCAQEEIGRhzmjkwFXCZN/CnajZv9soTS/TJlMR9r+peCSsZdVkoAoGCCqGSM49
AwEHoUQDQgAESUGuJN7v5I9T+CiypT4ODFUDyVw1rhGYlbn2znWWIoeSkZqQRz2o
CwJugjv7rKlPJpZQt17+7KRvEV4IELXVCQ==
-----END EC PRIVATE KEY-----
)PEM";

void testGeminiProtocol() {
	std::string dir = tempPath("gemini_protocol");
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir);
	std::string cert_path = dir + "/cert.pem";
	std::string key_path = dir + "/key.pem";
	writeTextFile(cert_path, gemini_test_cert);
	writeTextFile(key_path, gemini_test_key);

	const char *old_cert = std::getenv("SSL_CERT_FILE");
	std::string saved_cert = old_cert == nullptr ? std::string() : std::string(old_cert);
	bool had_cert = old_cert != nullptr;
	::setenv("SSL_CERT_FILE", cert_path.c_str(), 1);
	{
		MiniGeminiServer server(cert_path, key_path);
		std::string base = "gemini://localhost:" + std::to_string(server.port());

		HttpClient blocked;
		FetchResult blocked_page = blocked.get(base + "/hello");
		assert(!blocked_page.ok);
		assert(blocked_page.error.find("blocked") != std::string::npos);
		assert(server.acceptedCount() == 0);

		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);

		FetchResult hello = client.get(base + "/hello");
		assert(hello.ok);
		assert(hello.status_code == 20);
		assert(hello.content_type == "text/gemini");
		assert(hello.html.find("# Gemini Hello") != std::string::npos);
		assert(server.lastRequest().find("gemini://localhost:" +
		                                 std::to_string(server.port()) +
		                                 "/hello\r\n") != std::string::npos);
		Document hello_doc = document_from_response(hello.html, hello.content_type,
		                                            hello.effective_url);
		bool hello_link = false;
		for (const Link &link : hello_doc.links) {
			if (link.href == "/next") {
				hello_link = true;
			}
		}
		assert(hello_link);

		std::string ip_base = "gemini://127.0.0.1:" + std::to_string(server.port());
		FetchResult plain = client.get(ip_base + "/next");
		assert(plain.ok);
		assert(plain.content_type == "text/plain");
		assert(plain.html == "plain gemini\n");

		FetchResult redirect = client.get(base + "/redirect");
		assert(redirect.ok);
		assert(redirect.html.find("# Gemini Hello") != std::string::npos);
		assert(redirect.effective_url == base + "/hello");

		FetchResult input = client.get(base + "/input");
		assert(!input.ok);
		assert(input.input_required);
		assert(!input.input_sensitive);
		assert(input.input_prompt == "Enter name");
		assert(input.effective_url == base + "/input");

		FetchResult answered = client.get(base + "/input?Ada%20Lovelace");
		assert(answered.ok);
		assert(answered.html == "Hello Ada Lovelace\r\n");

		FetchResult secret = client.get(base + "/secret");
		assert(!secret.ok);
		assert(secret.input_required);
		assert(secret.input_sensitive);
		assert(secret.input_prompt == "Password");

		FetchResult error = client.get(base + "/error");
		assert(!error.ok);
		assert(error.status_code == 51);
		assert(error.error.find("Gemini error 51") != std::string::npos);

		client.setMaxRedirects(0);
		FetchResult no_redirect = client.get(base + "/redirect");
		assert(!no_redirect.ok);
		assert(no_redirect.error.find("redirect") != std::string::npos);
		client.setMaxRedirects(5);

		FetchResult loop = client.get(base + "/loop");
		assert(!loop.ok);
		assert(loop.error.find("too many redirects") != std::string::npos);

		client.setMaxResponseBytes(5);
		FetchResult large = client.get(base + "/large");
		assert(!large.ok);
		assert(large.error == "response too large");
		client.setMaxResponseBytes(6);
		FetchResult exact = client.get(base + "/large");
		assert(exact.ok);
		assert(exact.html == "123456");
		client.setMaxResponseBytes(32 * 1024 * 1024);

		FetchResult binary = client.get(base + "/binary");
		assert(binary.ok);
		assert(binary.content_type == "image/png");
		assert(binary.html.size() == 10);
		Document binary_doc = document_from_response(binary.html, binary.content_type,
		                                            binary.effective_url);
		assert(binary_doc.text.find("Unsupported content") != std::string::npos);
		assert(binary_doc.text.find("image/png") != std::string::npos);

		DownloadOptions download_options;
		download_options.allow_private_addresses = true;
		download_options.connect_timeout_seconds = 2;
		download_options.low_speed_time_seconds = 2;
		DownloadResult binary_download = download_url(
			base + "/binary", dir + "/image.bin", "auto", download_options);
		assert(binary_download.ok);
		assert(readAll(binary_download.path).size() == 10);

		download_options.low_speed_time_seconds = 1;
		DownloadResult slow_download = download_url(
			base + "/slow", dir + "/slow.txt", "auto", download_options);
		assert(slow_download.ok);
		assert(readAll(slow_download.path) == "xxxxx");

		::setenv("SSL_CERT_FILE", "/nonexistent/bare-test-cert.pem", 1);
		FetchResult untrusted = client.get(base + "/hello");
		assert(!untrusted.ok);
		assert(untrusted.error.find("certificate verification failed") !=
		       std::string::npos);
	}
	if (had_cert) {
		::setenv("SSL_CERT_FILE", saved_cert.c_str(), 1);
	} else {
		::unsetenv("SSL_CERT_FILE");
	}
	std::filesystem::remove_all(dir, ec);
}

void testNativeTcpProtocols() {
	{
		std::mutex mutex;
		std::string last_line;
		std::string last_body;
		MiniTcpServer server([&](int fd) {
			std::string data = readSocketUntil(fd, '\n');
			size_t line_end = data.find("\r\n");
			if (line_end == std::string::npos) {
				return;
			}
			std::string line = data.substr(0, line_end);
			std::string rest = data.substr(line_end + 2);
			size_t first = line.find(' ');
			size_t second = first == std::string::npos
				? std::string::npos
				: line.find(' ', first + 1);
			std::string path = second == std::string::npos
				? std::string()
				: line.substr(first + 1, second - first - 1);
			size_t length = second == std::string::npos
				? 0
				: static_cast<size_t>(std::strtoul(line.substr(second + 1).c_str(), nullptr, 10));
			while (rest.size() < length) {
				char buffer[1024];
				ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
				if (count <= 0) {
					break;
				}
				rest.append(buffer, static_cast<size_t>(count));
			}
			{
				std::lock_guard<std::mutex> lock(mutex);
				last_line = line;
				last_body = rest.substr(0, std::min(length, rest.size()));
			}
			if (path.rfind("/hello", 0) == 0) {
				sendAllFd(fd, "2 text/gemini\r\n# Spartan\n=> /next Next\n");
			} else if (path.rfind("/echo", 0) == 0) {
				sendAllFd(fd, "2 text/plain\r\n" + last_body);
			} else if (path.rfind("/redirect", 0) == 0) {
				sendAllFd(fd, "3 /hello\r\n");
			} else if (path.rfind("/cross", 0) == 0) {
				sendAllFd(fd, "3 spartan://example.com/x\r\n");
			} else if (path.rfind("/error", 0) == 0) {
				sendAllFd(fd, "4 Bad path\r\n");
			} else {
				sendAllFd(fd, "2 text/plain\r\nok\r\n");
			}
		});
		std::string base = "spartan://127.0.0.1:" + std::to_string(server.port());
		HttpClient blocked;
		FetchResult blocked_page = blocked.get(base + "/hello");
		assert(!blocked_page.ok);
		assert(blocked_page.error.find("blocked") != std::string::npos);
		assert(server.acceptedCount() == 0);

		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);
		FetchResult hello = client.get(base + "/hello");
		assert(hello.ok);
		assert(hello.status_code == 2);
		assert(hello.content_type == "text/gemini");
		assert(hello.html.find("# Spartan") != std::string::npos);
		{
			std::lock_guard<std::mutex> lock(mutex);
			assert(last_line == "127.0.0.1 /hello 0");
			assert(last_body.empty());
		}
		Document hello_doc = document_from_response(hello.html, hello.content_type,
		                                            hello.effective_url);
		bool next_link = false;
		for (const Link &link : hello_doc.links) {
			if (link.href == "/next") {
				next_link = true;
			}
		}
		assert(next_link);

		FetchResult echo = client.get(base + "/echo?hello%20world");
		assert(echo.ok);
		assert(echo.content_type == "text/plain");
		assert(echo.html == "hello world");
		{
			std::lock_guard<std::mutex> lock(mutex);
			assert(last_line == "127.0.0.1 /echo 11");
			assert(last_body == "hello world");
		}

		FetchResult redirect = client.get(base + "/redirect");
		assert(redirect.ok);
		assert(redirect.html.find("# Spartan") != std::string::npos);
		assert(redirect.effective_url == base + "/hello");

		FetchResult cross = client.get(base + "/cross");
		assert(!cross.ok);
		assert(cross.error.find("same host") != std::string::npos);

		FetchResult error = client.get(base + "/error");
		assert(!error.ok);
		assert(error.error.find("Spartan client error: Bad path") != std::string::npos);
	}
	{
		std::mutex mutex;
		std::string last_request;
		MiniTcpServer server([&](int fd) {
			std::string data = readSocketUntil(fd, '\n');
			{
				std::lock_guard<std::mutex> lock(mutex);
				last_request = data;
			}
			sendAllFd(fd, "Login: alice\tName: Alice\n");
		});
		std::string base = "finger://127.0.0.1:" + std::to_string(server.port());
		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);
		FetchResult alice = client.get(base + "/alice");
		assert(alice.ok);
		assert(alice.content_type == "text/plain");
		assert(alice.html == "Login: alice\tName: Alice\n");
		{
			std::lock_guard<std::mutex> lock(mutex);
			assert(last_request == "alice\r\n");
		}
		Document doc = document_from_response(alice.html, alice.content_type,
		                                      alice.effective_url);
		assert(doc.text.find("Login: alice") != std::string::npos);
		assert(doc.text.find("Alice") != std::string::npos);

		FetchResult empty = client.get(base + "/");
		assert(empty.ok);
		{
			std::lock_guard<std::mutex> lock(mutex);
			assert(last_request == "\r\n");
		}
	}
	{
		int gopher_port = 0;
		std::mutex mutex;
		std::vector<std::string> selectors;
		MiniTcpServer server([&](int fd) {
			std::string data = readSocketUntil(fd, '\n');
			std::string selector = data;
			while (!selector.empty() &&
			       (selector.back() == '\n' || selector.back() == '\r')) {
				selector.pop_back();
			}
			{
				std::lock_guard<std::mutex> lock(mutex);
				selectors.push_back(selector);
			}
			if (selector.empty() || selector == "/dir") {
				std::string port_text = std::to_string(gopher_port);
				std::string menu =
					"1Subdir\t/subdir\t127.0.0.1\t" + port_text + "\r\n" +
					"0Text\t/txt\t127.0.0.1\t" + port_text + "\r\n" +
					"iInfo\tfake\t(NULL)\t0\r\n.\r\n";
				sendAllFd(fd, menu);
			} else {
				sendAllFd(fd, "hello gopher text\r\n");
			}
		});
		gopher_port = server.port();
		std::string base = "gopher://127.0.0.1:" + std::to_string(server.port());
		HttpClient blocked;
		FetchResult blocked_page = blocked.get(base + "/1");
		assert(!blocked_page.ok);
		assert(blocked_page.error.find("blocked") != std::string::npos);
		assert(server.acceptedCount() == 0);

		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);
		FetchResult menu = client.get(base + "/1");
		assert(menu.ok);
		assert(menu.content_type.empty());
		assert(menu.html.find("Subdir") != std::string::npos);
		Document menu_doc = document_from_response(menu.html, menu.content_type,
		                                           menu.effective_url);
		assert(menu_doc.text.find("Info") != std::string::npos);
		bool subdir_link = false;
		bool text_link = false;
		for (const Link &link : menu_doc.links) {
			if (link.href == base + "/1/subdir") {
				subdir_link = true;
			}
			if (link.href == base + "/0/txt") {
				text_link = true;
			}
		}
		assert(subdir_link && text_link);

		FetchResult text = client.get(base + "/0/txt");
		assert(text.ok);
		assert(text.html == "hello gopher text\r\n");
		Document text_doc = document_from_response(text.html, text.content_type,
		                                           text.effective_url);
		assert(text_doc.text.find("hello gopher text") != std::string::npos);
		{
			std::lock_guard<std::mutex> lock(mutex);
			assert(selectors.size() == 2);
			assert(selectors[0].empty());
			assert(selectors[1] == "/txt");
		}
	}
#ifdef BARE_HAVE_SMB
	{
		HttpClient blocked;
		FetchResult blocked_page = blocked.get("smb://127.0.0.1/share/file.txt");
		assert(!blocked_page.ok);
		assert(blocked_page.error == "blocked non-public address");

		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(1, 1);
		FetchResult refused = client.get("smb://127.0.0.1:445/share/file.txt");
		assert(!refused.ok);
		assert(refused.error.find("SMB") != std::string::npos);

		FetchResult missing_host = client.get("smb:///share/file.txt");
		assert(!missing_host.ok);
		assert(missing_host.error.find("missing SMB host") != std::string::npos);

		FetchResult post = client.post("smb://127.0.0.1:445/share/file.txt", "x");
		assert(!post.ok);
		assert(post.error.find("POST is not supported") != std::string::npos);
	}
#else
	{
		HttpClient client;
		FetchResult unsupported = client.get("smb://127.0.0.1/share/file.txt");
		assert(!unsupported.ok);
		assert(unsupported.error.find("built without libsmbclient") != std::string::npos);
	}
#endif
}

void testFtpProtocol() {
	auto ftp_handler = [](int fd) {
		sendAllFd(fd, "220 bare test ftp\r\n");
		std::string pending;
		int passive_fd = -1;
		auto close_passive = [&]() {
			if (passive_fd >= 0) {
				::close(passive_fd);
				passive_fd = -1;
			}
		};
		auto open_passive = [&]() -> int {
			close_passive();
			int listener = ::socket(AF_INET, SOCK_STREAM, 0);
			if (listener < 0) {
				return -1;
			}
			int reuse = 1;
			::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
			struct sockaddr_in address{};
			address.sin_family = AF_INET;
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			address.sin_port = 0;
			assert(::bind(listener, reinterpret_cast<struct sockaddr *>(&address),
			              sizeof(address)) == 0);
			assert(::listen(listener, 1) == 0);
			socklen_t length = sizeof(address);
			assert(::getsockname(listener, reinterpret_cast<struct sockaddr *>(&address),
			                     &length) == 0);
			passive_fd = listener;
			return ntohs(address.sin_port);
		};
		auto accept_data = [&]() -> int {
			if (passive_fd < 0) {
				return -1;
			}
			struct pollfd pfd{passive_fd, POLLIN, 0};
			int ready = ::poll(&pfd, 1, 2000);
			if (ready <= 0) {
				close_passive();
				return -1;
			}
			int data = ::accept(passive_fd, nullptr, nullptr);
			close_passive();
			return data;
		};
		while (true) {
			size_t line_end = pending.find("\r\n");
			while (line_end == std::string::npos) {
				char buffer[1024];
				ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
				if (count <= 0) {
					close_passive();
					return;
				}
				pending.append(buffer, static_cast<size_t>(count));
				if (pending.size() > 65536) {
					close_passive();
					return;
				}
				line_end = pending.find("\r\n");
			}
			std::string line = pending.substr(0, line_end);
			pending.erase(0, line_end + 2);
			std::string upper = line;
			for (char &c : upper) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			if (upper.rfind("USER", 0) == 0) {
				sendAllFd(fd, "331 need pass\r\n");
			} else if (upper.rfind("PASS", 0) == 0) {
				sendAllFd(fd, "230 ok\r\n");
			} else if (upper.rfind("PWD", 0) == 0) {
				sendAllFd(fd, "257 \"/\"\r\n");
			} else if (upper.rfind("CWD", 0) == 0) {
				sendAllFd(fd, "250 ok\r\n");
			} else if (upper.rfind("TYPE", 0) == 0) {
				sendAllFd(fd, "200 ok\r\n");
			} else if (upper.rfind("EPSV", 0) == 0) {
				int passive_port = open_passive();
				sendAllFd(fd, "229 Entering Extended Passive Mode (|||" +
				              std::to_string(passive_port) + "|)\r\n");
			} else if (upper.rfind("PASV", 0) == 0) {
				int passive_port = open_passive();
				sendAllFd(fd, "227 Entering Passive Mode (127,0,0,1," +
				              std::to_string(passive_port / 256) + "," +
				              std::to_string(passive_port % 256) + ")\r\n");
			} else if (upper.rfind("LIST", 0) == 0 ||
			           upper.rfind("NLST", 0) == 0) {
				sendAllFd(fd, "150 opening data\r\n");
				int data = accept_data();
				if (data >= 0) {
					std::string listing = upper.rfind("NLST", 0) == 0
						? "hello.txt\r\nsubdir\r\n"
						: "-rw-r--r-- 1 user group 5 Jan 01 00:00 hello.txt\r\n"
						  "drwxr-xr-x 2 user group 4096 Jan 01 00:00 subdir\r\n";
					sendAllFd(data, listing);
					::close(data);
				}
				sendAllFd(fd, "226 done\r\n");
			} else if (upper.rfind("RETR", 0) == 0) {
				sendAllFd(fd, "150 opening data\r\n");
				int data = accept_data();
				if (data >= 0) {
					sendAllFd(data, "hello ftp\n");
					::close(data);
				}
				sendAllFd(fd, "226 done\r\n");
			} else if (upper.rfind("SIZE", 0) == 0) {
				sendAllFd(fd, "213 10\r\n");
			} else if (upper.rfind("QUIT", 0) == 0) {
				sendAllFd(fd, "221 bye\r\n");
				close_passive();
				return;
			} else {
				sendAllFd(fd, "200 ok\r\n");
			}
		}
	};

	MiniTcpServer server(ftp_handler);
	std::string base = "ftp://127.0.0.1:" + std::to_string(server.port());
	HttpClient blocked;
	FetchResult blocked_listing = blocked.get(base + "/");
	assert(!blocked_listing.ok);
	assert(blocked_listing.error.find("blocked") != std::string::npos);
	assert(server.acceptedCount() == 0);

	std::string dir = tempPath("ftp_protocol");
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir);
	{
		HttpClient client;
		client.setAllowPrivateAddresses(true);
		client.setTimeouts(2, 2);
		FetchResult listing = client.get(base + "/");
		assert(listing.ok);
		assert(listing.html.find("hello.txt") != std::string::npos);
		assert(listing.html.find("subdir") != std::string::npos);
		Document listing_doc = document_from_response(listing.html, listing.content_type,
		                                             listing.effective_url);
		bool file_link = false;
		bool dir_link = false;
		for (const Link &link : listing_doc.links) {
			if (link.href == base + "/hello.txt") {
				file_link = true;
			}
			if (link.href == base + "/subdir/") {
				dir_link = true;
			}
		}
		assert(file_link && dir_link);

		FetchResult file = client.get(base + "/hello.txt");
		assert(file.ok);
		assert(file.html == "hello ftp\n");
		Document file_doc = document_from_response(file.html, file.content_type,
		                                          file.effective_url);
		assert(file_doc.text.find("hello ftp") != std::string::npos);
	}
	DownloadOptions options;
	options.allow_private_addresses = true;
	options.connect_timeout_seconds = 2;
	options.low_speed_time_seconds = 2;
	DownloadResult saved = download_url(base + "/hello.txt", dir + "/hello.txt", "auto", options);
	assert(saved.ok);
	assert(readAll(saved.path) == "hello ftp\n");
	DownloadResult blocked_download = download_url(base + "/hello.txt", dir + "/blocked.txt");
	assert(!blocked_download.ok);
	assert(blocked_download.error.find("blocked") != std::string::npos);
	assert(!std::filesystem::exists(dir + "/blocked.txt"));
	std::filesystem::remove_all(dir, ec);
}

void testTorRouting() {
	assert(tor_install_hint_from_os_release("ID=arch\n").find("pacman") != std::string::npos);
	assert(tor_install_hint_from_os_release("ID=ubuntu\nID_LIKE=debian\n").find("apt") !=
	       std::string::npos);
	assert(tor_install_hint_from_os_release("ID=fedora\n").find("dnf") != std::string::npos);
	assert(tor_install_hint_from_os_release("ID=unknown\n").find("package manager") !=
	       std::string::npos);

	std::string error;
	std::string bridges = normalize_bridge_lines(
	    "Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0\n"
	    "# comment\n"
	    "obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD\n",
	    error);
	assert(error.empty());
	assert(bridges ==
	       "Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0\n"
	       "Bridge obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD");
	assert(normalize_bridge_lines("", error).empty() && !error.empty());
	error.clear();
	assert(normalize_bridge_lines("Bridge meek 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC", error).empty() &&
	       !error.empty());
	error.clear();
	assert(normalize_bridge_lines("Bridge obfs4 192.0.2.1:443 AAAA", error).empty() &&
	       !error.empty());
	error.clear();
	assert(normalize_bridge_lines(
	           "Bridge obfs4 192.0.2.1:443 " + std::string(39, 'A') + " cert=CCCC",
	           error).empty() &&
	       !error.empty());
	error.clear();
	assert(normalize_bridge_lines(
	           "Bridge obfs4 192.0.2.1:99999 " + std::string(40, 'A') + " cert=CCCC",
	           error).empty() &&
	       !error.empty());
	error.clear();
	assert(normalize_bridge_lines(
	           "Bridge obfs4 192.0.2.1:443 " + std::string(40, 'Z') + " cert=CCCC",
	           error).empty() &&
	       !error.empty());

	error.clear();
	std::string moat_raw = parse_moat_bridges(
	    "{\"data\":[{\"id\":\"x\",\"attributes\":{\"bridges\":["
	    "\"obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0\""
	    "]} }]}",
	    error);
	assert(error.empty());
	assert(moat_raw ==
	       "Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0");
	error.clear();
	std::string moat_objects = parse_moat_bridges(
	    "{\"data\":[{\"type\":\"circumvention\",\"attributes\":{\"bridges\":["
	    "{\"type\":\"obfs4\",\"address\":\"192.0.2.2\",\"port\":8443,"
	    "\"fingerprint\":\"BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB\","
	    "\"cert\":\"DDDD\",\"iat-mode\":0}]}}]}",
	    error);
	assert(error.empty());
	assert(moat_objects ==
	       "Bridge obfs4 192.0.2.2:8443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD iat-mode=0");
	error.clear();
	assert(parse_moat_bridges("{\"bridges\":[]}", error).empty());
	assert(error.find("no obfs4") != std::string::npos);

	Config tor_config;
	tor_config.tor_proxy_host = "127.0.0.1";
	tor_config.tor_proxy_port = 9050;
	error.clear();
	std::string torrc = generate_torrc(tor_config, bridges, "/usr/bin/obfs4proxy",
	                                  "/tmp/bare-data", "/tmp/bare.log", error);
	assert(error.empty());
	assert(torrc.find("DataDirectory /tmp/bare-data\n") != std::string::npos);
	assert(torrc.find("SocksPort 127.0.0.1:9050\n") != std::string::npos);
	assert(torrc.find("Log notice file /tmp/bare.log\n") != std::string::npos);
	assert(torrc.find("ClientTransportPlugin obfs4 exec /usr/bin/obfs4proxy\n") !=
	       std::string::npos);
	assert(torrc.find("UseBridges 1\n") != std::string::npos);
	assert(torrc.find("Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0\n") !=
	       std::string::npos);
	assert(torrc.find("Bridge obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD\n") !=
	       std::string::npos);
	assert(torrc.find("ClientOnly 1\n") != std::string::npos);

	error.clear();
	std::string plain_torrc = generate_torrc(tor_config, "", "/usr/bin/obfs4proxy",
	                                        "/tmp/bare-data", "/tmp/bare.log", error);
	assert(error.empty());
	assert(plain_torrc.find("UseBridges 0\n") != std::string::npos);
	assert(plain_torrc.find("ClientTransportPlugin") == std::string::npos);

	error.clear();
	tor_config.tor_proxy_host = "bad host";
	assert(generate_torrc(tor_config, bridges, "/usr/bin/obfs4proxy", "/tmp/bare-data",
	                      "/tmp/bare.log", error).empty());
	assert(!error.empty());
	error.clear();
	tor_config.tor_proxy_host = "0.0.0.0";
	assert(generate_torrc(tor_config, bridges, "/usr/bin/obfs4proxy", "/tmp/bare-data",
	                      "/tmp/bare.log", error).empty());
	assert(!error.empty());
	error.clear();
	tor_config.tor_proxy_host = "203.0.113.10";
	assert(generate_torrc(tor_config, bridges, "/usr/bin/obfs4proxy", "/tmp/bare-data",
	                      "/tmp/bare.log", error).empty());
	assert(error.find("local") != std::string::npos);
	error.clear();
	tor_config.tor_proxy_host = "::1";
	tor_config.tor_proxy_port = 9150;
	torrc = generate_torrc(tor_config, bridges, "/usr/bin/obfs4proxy", "/tmp/bare-data",
	                        "/tmp/bare.log", error);
	assert(error.empty());
	assert(torrc.find("SocksPort [::1]:9150\n") != std::string::npos);

	{
		std::string base = tempPath("tor_routing");
		std::error_code ec;
		std::filesystem::remove_all(base, ec);
		std::filesystem::create_directories(base);
		const char *old_xdg_config = std::getenv("XDG_CONFIG_HOME");
		bool had_xdg_config = old_xdg_config != nullptr;
		std::string saved_xdg_config =
			had_xdg_config ? std::string(old_xdg_config) : std::string();
		std::string xdg_config = base + "/config";
		::setenv("XDG_CONFIG_HOME", xdg_config.c_str(), 1);
		const char *old_path = std::getenv("PATH");
		bool had_path = old_path != nullptr;
		std::string saved_path = had_path ? std::string(old_path) : std::string();

		int closed_port = 0;
		{
			MiniSocks5Server socks;
			closed_port = socks.port();
			HttpClient client;
			client.setTimeouts(2, 2);
			client.setTorProxy(true, "127.0.0.1", socks.port());
			FetchResult onion = client.get("http://abcdef.onion/hello");
			assert(onion.ok);
			assert(onion.html == "hello");
			auto onion_target = socks.lastTarget();
			assert(onion_target.first == "abcdef.onion");
			assert(onion_target.second == 80);
			FetchResult regular = client.get("http://example.com/path");
			assert(regular.ok);
			assert(regular.html == "hello");
			auto regular_target = socks.lastTarget();
			assert(regular_target.first == "example.com");
			assert(regular_target.second == 80);
			FetchResult tor_alias = client.get("tor://example.com/via-tor");
			assert(tor_alias.ok);
			assert(tor_alias.html == "hello");
			auto alias_target = socks.lastTarget();
			assert(alias_target.first == "example.com");
			assert(alias_target.second == 80);

			HttpClient disabled;
			disabled.setTimeouts(2, 2);
			int before = socks.acceptedCount();
			FetchResult blocked = disabled.get("http://abcdef.onion/");
			assert(!blocked.ok);
			assert(blocked.error.find("Tor is disabled") != std::string::npos);
			FetchResult blocked_alias = disabled.get("tor://example.com/");
			assert(!blocked_alias.ok);
			assert(blocked_alias.error.find("Tor is disabled") != std::string::npos);
			assert(socks.acceptedCount() == before);

			FetchResult non_http_onion = disabled.get("file://abcdef.onion/tmp/x");
			assert(!non_http_onion.ok);
			assert(non_http_onion.error.find("only HTTP(S)") != std::string::npos);

			Config reuse_config;
			reuse_config.tor_enabled = true;
			reuse_config.tor_proxy_host = "127.0.0.1";
			reuse_config.tor_proxy_port = socks.port();
			reuse_config.tor_bridge_mode = "manual";
			reuse_config.tor_manual_bridges =
			    "Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0";
			TorManager manager;
			TorStatus status = manager.ensureRunning(reuse_config);
			assert(status.ok);
			assert(status.reused);
			assert(!status.started);
			assert(!manager.running());
		}
		{
			MiniTcpServer plain([](int fd) {
				char byte = 0;
				(void)::recv(fd, &byte, 1, 0);
			});
			Config non_socks;
			non_socks.tor_enabled = true;
			non_socks.tor_proxy_host = "127.0.0.1";
			non_socks.tor_proxy_port = plain.port();
			non_socks.tor_bridge_mode = "off";
			TorManager manager;
			TorStatus status = manager.ensureRunning(non_socks);
			assert(!status.ok);
			assert(status.error.find("not a SOCKS5 proxy") != std::string::npos);
		}
		{
			std::string dir = base + "/downloads";
			std::filesystem::create_directories(dir);
			MiniSocks5Server socks;
			DownloadOptions options;
			options.connect_timeout_seconds = 2;
			options.low_speed_time_seconds = 2;
			options.tor_enabled = true;
			options.tor_proxy_host = "127.0.0.1";
			options.tor_proxy_port = socks.port();
			DownloadResult saved = download_url("http://abcdef.onion/file.txt",
			                                    dir + "/out.txt", "auto", options);
			assert(saved.ok);
			assert(readAll(saved.path) == "hello");
			auto target = socks.lastTarget();
			assert(target.first == "abcdef.onion");
			assert(target.second == 80);
			DownloadResult alias_saved = download_url(
			    "tor://example.com/file.txt", dir + "/alias.txt", "auto", options);
			assert(alias_saved.ok);
			assert(readAll(alias_saved.path) == "hello");
			auto alias_target = socks.lastTarget();
			assert(alias_target.first == "example.com");
			assert(alias_target.second == 80);

			DownloadOptions disabled_options;
			DownloadResult blocked = download_url(
			    "http://abcdef.onion/file.txt", dir + "/blocked.txt", "auto",
			    disabled_options);
			assert(!blocked.ok);
			assert(blocked.error.find("Tor is disabled") != std::string::npos);
			assert(!std::filesystem::exists(dir + "/blocked.txt"));
			DownloadResult blocked_alias = download_url(
			    "tor://example.com/file.txt", dir + "/blocked-alias.txt", "auto",
			    disabled_options);
			assert(!blocked_alias.ok);
			assert(blocked_alias.error.find("Tor is disabled") != std::string::npos);
			assert(!std::filesystem::exists(dir + "/blocked-alias.txt"));
		}
		{
			::setenv("PATH", "/nonexistent", 1);
			Config missing_config;
			missing_config.tor_enabled = true;
			missing_config.tor_proxy_host = "127.0.0.1";
			missing_config.tor_proxy_port = closed_port;
			missing_config.tor_bridge_mode = "manual";
			missing_config.tor_manual_bridges =
			    "Bridge obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0";
			TorManager manager;
			TorStatus status = manager.ensureRunning(missing_config);
			assert(!status.ok);
			assert(status.error.find("tor executable not found") != std::string::npos);
			assert(status.error.find("Install with:") != std::string::npos);

			std::string auto_cache =
			    xdg_config + "/bare/tor/auto-bridges";
			std::string cache_error;
			assert(write_file_atomic(
			    auto_cache,
			    "Bridge obfs4 192.0.2.1:443 "
			    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC iat-mode=0\n",
			    &cache_error));
			Config auto_config;
			auto_config.tor_enabled = true;
			auto_config.tor_proxy_host = "127.0.0.1";
			auto_config.tor_proxy_port = closed_port;
			auto_config.tor_bridge_mode = "auto";
			TorManager auto_manager;
			TorStatus auto_status = auto_manager.ensureRunning(auto_config);
			assert(!auto_status.ok);
			assert(auto_status.error.find("tor executable not found") != std::string::npos);

			Config remote_config;
			remote_config.tor_enabled = true;
			remote_config.tor_proxy_host = "203.0.113.10";
			remote_config.tor_proxy_port = 9050;
			remote_config.tor_bridge_mode = "manual";
			remote_config.tor_manual_bridges = missing_config.tor_manual_bridges;
			TorManager remote_manager;
			TorStatus remote_status = remote_manager.ensureRunning(remote_config);
			assert(!remote_status.ok);
			assert(remote_status.error.find("not reachable") != std::string::npos);
			if (had_path) {
				::setenv("PATH", saved_path.c_str(), 1);
			} else {
				::unsetenv("PATH");
			}

			// off mode must skip obfs4proxy lookup and generate direct Tor config.
			std::string fake_bin = base + "/fake-bin";
			std::filesystem::create_directories(fake_bin);
			std::string fake_tor = fake_bin + "/tor";
			std::string fake_args = base + "/fake-tor-args";
			{
				std::ofstream out(fake_tor);
				out << "#!/bin/sh\n"
				    << "printf '%s\\n' \"$@\" > '" << fake_args << "'\n"
				    << "exit 1\n";
			}
			assert(::chmod(fake_tor.c_str(), 0755) == 0);
			::setenv("PATH", fake_bin.c_str(), 1);
			Config off_config;
			off_config.tor_enabled = true;
			off_config.tor_proxy_host = "127.0.0.1";
			off_config.tor_proxy_port = closed_port;
			off_config.tor_bridge_mode = "off";
			TorManager off_manager;
			TorStatus off_status = off_manager.ensureRunning(off_config);
			assert(!off_status.ok);
			assert(off_status.error.find("Tor exited during startup") != std::string::npos);
			assert(off_status.error.find("obfs4proxy") == std::string::npos);
			std::string off_torrc_path = xdg_config + "/bare/tor/torrc";
			std::string off_torrc = readAll(off_torrc_path);
			assert(off_torrc.find("UseBridges 0\n") != std::string::npos);
			assert(off_torrc.find("ClientTransportPlugin") == std::string::npos);
			assert(readAll(fake_args).find(off_torrc_path) != std::string::npos);
			if (had_path) {
				::setenv("PATH", saved_path.c_str(), 1);
			} else {
				::unsetenv("PATH");
			}
		}
		if (had_xdg_config) {
			::setenv("XDG_CONFIG_HOME", saved_xdg_config.c_str(), 1);
		} else {
			::unsetenv("XDG_CONFIG_HOME");
		}
		std::filesystem::remove_all(base, ec);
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
		assert(c.protocols.ftp && c.protocols.sftp && c.protocols.gopher &&
		       c.protocols.gemini && c.protocols.spartan && c.protocols.finger &&
		       c.protocols.file && c.protocols.smb &&
		       c.protocols.directory_listing && c.protocols.show_hidden_files);
		assert(!c.tor_enabled);
		assert(c.tor_proxy_host == "127.0.0.1");
		assert(c.tor_proxy_port == 9050);
		assert(c.tor_bridge_mode == "auto");
		assert(c.tor_manual_bridges.empty());
		c.history_limit = 7;
		c.save_history = false;
		assert(c.save());
		std::string saved = readAll(cfg_path);
		assert(saved.find("history_limit=7\n") != std::string::npos);
		assert(saved.find("save_history=0\n") != std::string::npos);
		assert(saved.find("http_version=1.1\n") != std::string::npos);
		assert(saved.find("tor_enabled=0\n") != std::string::npos);
		assert(saved.find("tor_proxy_host=127.0.0.1\n") != std::string::npos);
		assert(saved.find("tor_proxy_port=9050\n") != std::string::npos);
		assert(saved.find("tor_bridge_mode=auto\n") != std::string::npos);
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
			    << "tor_enabled=maybe\n"
			    << "tor_proxy_host=bad host\n"
			    << "tor_proxy_port=70000\n"
			    << "tor_bridge_mode=meek\n"
			    << "theme=neon\n"
			    << "link_color=rainbow\n"
			    << "fragment_color=bright_cyan\n"
			    << "status_bg=white\n"
			    << "show_logo=maybe\n"
			    << "enable_ftp=maybe\n"
			    << "enable_sftp=maybe\n"
			    << "enable_gopher=maybe\n"
			    << "enable_gemini=maybe\n"
			    << "enable_spartan=maybe\n"
			    << "enable_finger=maybe\n"
			    << "enable_file=maybe\n"
			    << "enable_smb=maybe\n"
			    << "directory_listing=maybe\n"
			    << "show_hidden_files=maybe\n"
			    << "underline_links=maybe\n"
			    << "status_hints=maybe\n"
			    << "tab_width=17\n"
			    << "page_width=1001\n";
		}
		Config invalid_config;
		assert(invalid_config.user_agent == "BareBrowser/0.3 (contact@example.com)");
		assert(invalid_config.connect_timeout == 10);
		assert(invalid_config.transfer_timeout == 30);
		assert(invalid_config.max_response_mb == 32);
		assert(invalid_config.max_redirects == 5);
		assert(!invalid_config.allow_private_addresses);
		assert(!invalid_config.tor_enabled);
		assert(invalid_config.tor_proxy_host == "127.0.0.1");
		assert(invalid_config.tor_proxy_port == 9050);
		assert(invalid_config.tor_bridge_mode == "auto");
		assert(invalid_config.tor_manual_bridges.empty());
		assert(invalid_config.protocols.ftp && invalid_config.protocols.sftp &&
		       invalid_config.protocols.gopher && invalid_config.protocols.gemini &&
		       invalid_config.protocols.spartan && invalid_config.protocols.finger &&
		       invalid_config.protocols.file && invalid_config.protocols.smb &&
		       invalid_config.protocols.directory_listing &&
		       invalid_config.protocols.show_hidden_files);
		assert(invalid_config.theme == "default");
		assert(invalid_config.link_color.empty());
		assert(invalid_config.fragment_color == "bright_cyan");
		assert(invalid_config.status_bg == "white");
		assert(invalid_config.show_logo);
		assert(invalid_config.underline_links);
		assert(invalid_config.status_hints);
		assert(invalid_config.tab_width == 4);
		assert(invalid_config.page_width == 0);

		{
			std::ofstream out(cfg_path);
			out << "tor_proxy_host=0.0.0.0\n";
		}
		Config wildcard_host_config;
		assert(wildcard_host_config.tor_proxy_host == "127.0.0.1");

		{
			std::ofstream out(cfg_path);
			out << "tor_bridge_mode=off\n";
		}
		Config off_bridge_config;
		assert(off_bridge_config.tor_bridge_mode == "off");

		assert(valid_theme("default"));
		assert(valid_theme("mono"));
		assert(valid_theme("green"));
		assert(valid_theme("amber"));
		assert(valid_theme("ocean"));
		assert(valid_theme("nord"));
		assert(valid_theme("gruvbox"));
		assert(valid_theme("solarized"));
		assert(valid_theme("dracula"));
		assert(valid_theme("rose-pine"));
		assert(valid_theme("tokyo"));
		assert(valid_theme("catppuccin"));
		assert(valid_theme("matrix"));
		assert(!valid_theme("neon"));
		assert(valid_color(""));
		assert(valid_color("red"));
		assert(valid_color("bright_cyan"));
		assert(!valid_color("orange"));
		assert(!valid_color("196"));

		{
			std::ofstream out(cfg_path);
			out << "user_agent=CustomUA/9\n"
			    << "connect_timeout=4\n"
			    << "transfer_timeout=90\n"
			    << "max_response_mb=64\n"
			    << "max_redirects=0\n"
			    << "allow_private_addresses=yes\n"
			    << "tor_enabled=yes\n"
			    << "tor_proxy_host=localhost\n"
			    << "tor_proxy_port=9150\n"
			    << "tor_bridge_mode=manual\n"
			    << "tor_manual_bridges=obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC\\nBridge obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD\n"
			    << "enable_ftp=off\n"
			    << "enable_sftp=false\n"
			    << "enable_gopher=no\n"
			    << "enable_gemini=0\n"
			    << "enable_spartan=off\n"
			    << "enable_finger=false\n"
			    << "enable_file=no\n"
			    << "enable_smb=0\n"
			    << "directory_listing=off\n"
			    << "show_hidden_files=false\n"
			    << "theme=amber\n"
			    << "link_color=bright_cyan\n"
			    << "fragment_color=red\n"
			    << "control_color=green\n"
			    << "accent_color=yellow\n"
			    << "selection_fg=black\n"
			    << "selection_bg=bright_white\n"
			    << "status_fg=black\n"
			    << "status_bg=bright_cyan\n"
			    << "show_logo=off\n"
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
		assert(loaded_new.tor_enabled);
		assert(loaded_new.tor_proxy_host == "localhost");
		assert(loaded_new.tor_proxy_port == 9150);
		assert(loaded_new.tor_bridge_mode == "manual");
		assert(loaded_new.tor_manual_bridges ==
		       "obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC\nBridge obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD");
		assert(!loaded_new.protocols.ftp && !loaded_new.protocols.sftp &&
		       !loaded_new.protocols.gopher && !loaded_new.protocols.gemini &&
		       !loaded_new.protocols.spartan && !loaded_new.protocols.finger &&
		       !loaded_new.protocols.file && !loaded_new.protocols.smb &&
		       !loaded_new.protocols.directory_listing &&
		       !loaded_new.protocols.show_hidden_files);
		assert(loaded_new.theme == "amber");
		assert(loaded_new.link_color == "bright_cyan");
		assert(loaded_new.fragment_color == "red");
		assert(loaded_new.control_color == "green");
		assert(loaded_new.accent_color == "yellow");
		assert(loaded_new.selection_fg == "black");
		assert(loaded_new.selection_bg == "bright_white");
		assert(loaded_new.status_fg == "black");
		assert(loaded_new.status_bg == "bright_cyan");
		assert(!loaded_new.show_logo);
		assert(!loaded_new.underline_links);
		assert(!loaded_new.status_hints);
		assert(loaded_new.tab_width == 8);
		assert(loaded_new.page_width == 80);

		loaded_new.protocols.ftp = true;
		loaded_new.protocols.gemini = true;
		loaded_new.protocols.show_hidden_files = true;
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
		assert(full_saved.find("tor_enabled=1\n") != std::string::npos);
		assert(full_saved.find("tor_proxy_host=localhost\n") != std::string::npos);
		assert(full_saved.find("tor_proxy_port=9150\n") != std::string::npos);
		assert(full_saved.find("tor_bridge_mode=manual\n") != std::string::npos);
		assert(full_saved.find(
		           "tor_manual_bridges=obfs4 192.0.2.1:443 AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA cert=CCCC\\n"
		           "Bridge obfs4 192.0.2.2:443 BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB cert=DDDD\n") != std::string::npos);
		assert(full_saved.find("enable_ftp=1\n") != std::string::npos);
		assert(full_saved.find("enable_sftp=0\n") != std::string::npos);
		assert(full_saved.find("enable_gopher=0\n") != std::string::npos);
		assert(full_saved.find("enable_gemini=1\n") != std::string::npos);
		assert(full_saved.find("enable_spartan=0\n") != std::string::npos);
		assert(full_saved.find("enable_finger=0\n") != std::string::npos);
		assert(full_saved.find("enable_file=0\n") != std::string::npos);
		assert(full_saved.find("enable_smb=0\n") != std::string::npos);
		assert(full_saved.find("directory_listing=0\n") != std::string::npos);
		assert(full_saved.find("show_hidden_files=1\n") != std::string::npos);
		assert(full_saved.find("theme=ocean\n") != std::string::npos);
		assert(full_saved.find("link_color=bright_cyan\n") != std::string::npos);
		assert(full_saved.find("status_bg=bright_cyan\n") != std::string::npos);
		assert(full_saved.find("show_logo=0\n") != std::string::npos);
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
	testTorRouting();
	testContentRendering();
	testCharsetDecoding();
	testFileProtocol();
	testGeminiProtocol();
	testNativeTcpProtocols();
	testFtpProtocol();
	testPersistence();
	std::printf("regression tests ok\n");
	return 0;
}
