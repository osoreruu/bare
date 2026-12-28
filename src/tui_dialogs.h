#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

std::string tuiBrowseList(const std::string &title,
                          const std::function<const std::vector<std::string> &()> &getItems,
                          const std::function<std::string(size_t)> &removeAt,
                          bool hasColors);
bool tuiMultiSelect(const std::string &title,
                    const std::vector<std::string> &labels,
                    std::vector<int> &selected,
                    bool hasColors);
