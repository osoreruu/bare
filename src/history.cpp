#include "history.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

static std::string historyPath() {
	const char *xdg = std::getenv("XDG_STATE_HOME");
	if (xdg != nullptr && *xdg != '\0') {
		return std::string(xdg) + "/bare/history";
	}
	const char *home = std::getenv("HOME");
	if (home != nullptr && *home != '\0') {
		return std::string(home) + "/.local/state/bare/history";
	}
	return ".bare_history";
}

History::History(size_t limit) : path_(historyPath()), limit_(limit) {
	std::error_code error;
	std::filesystem::path file(path_);
	if (file.has_parent_path()) {
		std::filesystem::create_directories(file.parent_path(), error);
	}
	load();
}

const std::vector<std::string> &History::items() const {
	return items_;
}

void History::load() {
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
	if (limit_ > 0 && items_.size() > limit_) {
		items_.resize(limit_);
	}
}

void History::save() const {
	std::string temporary = path_ + ".tmp";
	std::ofstream output(temporary, std::ios::trunc);
	for (const std::string &url : items_) {
		output << url << '\n';
	}
	output.close();
	std::error_code error;
	std::filesystem::rename(temporary, path_, error);
	if (error) {
		std::error_code ignored;
		std::filesystem::remove(temporary, ignored);
	}
}

void History::add(const std::string &url) {
	if (url.empty()) {
		return;
	}
	items_.erase(std::remove(items_.begin(), items_.end(), url), items_.end());
	items_.insert(items_.begin(), url);
	if (limit_ > 0 && items_.size() > limit_) {
		items_.resize(limit_);
	}
	save();
}

void History::setLimit(size_t limit) {
	limit_ = limit;
	if (limit_ > 0 && items_.size() > limit_) {
		items_.resize(limit_);
		save();
	}
}

bool History::remove(size_t index) {
	if (index >= items_.size()) {
		return false;
	}
	items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
	save();
	return true;
}
