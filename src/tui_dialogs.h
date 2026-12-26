#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

std::string tuiBrowseList(const std::string &title,
                          const std::function<const std::vector<std::string> &()> &getItems,
                          const std::function<void(size_t)> &removeAt,
                          bool hasColors);
