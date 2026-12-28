#pragma once
#include <cstddef>
#include <string>
#include <vector>

class History {
public:
	explicit History(size_t limit = 500, bool enabled = true);

	const std::vector<std::string> &items() const;
	const std::string &lastError() const;
	bool add(const std::string &url);
	bool remove(size_t index);
	bool setLimit(size_t limit);
	void setEnabled(bool enabled);

private:
	std::string path_;
	size_t limit_;
	bool enabled_;
	std::vector<std::string> items_;
	std::string last_error_;

	void load();
	bool save();
};
