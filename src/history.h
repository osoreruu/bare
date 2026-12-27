#pragma once
#include <cstddef>
#include <string>
#include <vector>

class History {
public:
	explicit History(size_t limit = 500);

	const std::vector<std::string> &items() const;
	void add(const std::string &url);
	bool remove(size_t index);
	void setLimit(size_t limit);

private:
	std::string path_;
	size_t limit_;
	std::vector<std::string> items_;

	void load();
	void save() const;
};
