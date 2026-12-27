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
#include "url.h"
#include <cassert>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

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
		h.add("https://one/");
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
		c.history_limit = 7;
		assert(c.save());
		std::string saved = readAll(cfg_path);
		assert(saved.find("history_limit=7\n") != std::string::npos);
		assert(saved.find("http_version=1.1\n") != std::string::npos);
		Config reloaded;
		assert(reloaded.history_limit == 7);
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
	std::filesystem::remove_all(base, ec);
}

} // namespace

int main() {
	assert(valid_http_version("auto"));
	assert(valid_http_version("1.1"));
	assert(!valid_http_version("2.0"));
	testParserAndForms();
	testUrl();
	testTuiText();
	testFileIo();
	testDownload();
	testPersistence();
	std::printf("regression tests ok\n");
	return 0;
}
