#pragma once
#include <string>
#include <vector>

class Bookmarks {
public:
	Bookmarks();

	const std::vector<std::string> &items() const;
	const std::string &lastError() const;
	bool add(const std::string &url);
	bool remove(size_t index);

private:
	std::vector<std::string> items_;
	std::string path_;
	std::string last_error_;

	void load();
	bool save();
};
