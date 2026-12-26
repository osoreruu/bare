#pragma once
#include <string>
#include <vector>

class Bookmarks {
public:
	Bookmarks();

	const std::vector<std::string> &items() const;
	bool add(const std::string &url);
	bool remove(size_t index);

private:
	std::vector<std::string> items_;
	std::string path_;

	void load();
	void save() const;
};
