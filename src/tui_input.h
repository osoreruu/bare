#pragma once
#include <string>

std::string tuiPromptInput(const std::string &label, std::string buffer,
                           bool *cancelled = nullptr, bool mask = false,
                           bool hasColors = false);
