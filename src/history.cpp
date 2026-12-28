#include "history.h"
#include "file_io.h"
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

History::History(size_t limit, bool enabled)
	: path_(historyPath()), limit_(limit), enabled_(enabled) {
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

const std::string &History::lastError() const {
	return last_error_;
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

bool History::save() {
	std::string content;
	for (const std::string &url : items_) {
		content += url;
		content.push_back('\n');
	}
	last_error_.clear();
	return write_file_atomic(path_, content, &last_error_);
}

bool History::add(const std::string &url) {
	last_error_.clear();
	if (url.empty() || !enabled_) {
		return true;
	}
	std::vector<std::string> previous = items_;
	items_.erase(std::remove(items_.begin(), items_.end(), url), items_.end());
	items_.insert(items_.begin(), url);
	if (limit_ > 0 && items_.size() > limit_) {
		items_.resize(limit_);
	}
	if (!save()) {
		items_ = std::move(previous);
		return false;
	}
	return true;
}

bool History::setLimit(size_t limit) {
	last_error_.clear();
	size_t previous_limit = limit_;
	std::vector<std::string> previous = items_;
	limit_ = limit;
	bool changed = false;
	if (limit_ > 0 && items_.size() > limit_) {
		items_.resize(limit_);
		changed = true;
	}
	if (changed && enabled_ && !save()) {
		limit_ = previous_limit;
		items_ = std::move(previous);
		return false;
	}
	return true;
}

void History::setEnabled(bool enabled) {
	enabled_ = enabled;
}

bool History::remove(size_t index) {
	last_error_.clear();
	if (index >= items_.size()) {
		return false;
	}
	std::vector<std::string> previous = items_;
	items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
	if (!save()) {
		items_ = std::move(previous);
		return false;
	}
	return true;
}
