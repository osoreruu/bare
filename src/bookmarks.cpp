#include "bookmarks.h"
#include "file_io.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

static std::string bookmarksPath() {
	const char *xdg = std::getenv("XDG_STATE_HOME");
	if (xdg != nullptr && *xdg != '\0') {
		return std::string(xdg) + "/bare/bookmarks";
	}
	const char *home = std::getenv("HOME");
	if (home != nullptr && *home != '\0') {
		return std::string(home) + "/.local/state/bare/bookmarks";
	}
	return ".bare_bookmarks";
}

Bookmarks::Bookmarks() : path_(bookmarksPath()) {
	std::error_code error;
	std::filesystem::path file(path_);
	if (file.has_parent_path()) {
		std::filesystem::create_directories(file.parent_path(), error);
	}
	load();
}

const std::vector<std::string> &Bookmarks::items() const {
	return items_;
}

void Bookmarks::load() {
	items_.clear();
	std::ifstream input(path_);
	std::string line;
	while (std::getline(input, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (!line.empty()) {
			items_.push_back(line);
		}
	}
}

void Bookmarks::save() const {
	std::string content;
	for (const std::string &url : items_) {
		content += url;
		content.push_back('\n');
	}
	write_file_atomic(path_, content);
}

bool Bookmarks::add(const std::string &url) {
	if (url.empty()) {
		return false;
	}
	if (std::find(items_.begin(), items_.end(), url) != items_.end()) {
		return false;
	}
	items_.push_back(url);
	save();
	return true;
}

bool Bookmarks::remove(size_t index) {
	if (index >= items_.size()) {
		return false;
	}
	items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
	save();
	return true;
}
