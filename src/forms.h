#pragma once
#include "parser.h"
#include <string>

std::string url_encode(const std::string &value);
std::string build_form_data(const Document &doc, int form_index, int submit_control = -1);
