#pragma once
#include "parser.h"
#include <string>

struct FormSubmission {
	std::string body;
	std::string content_type = "application/x-www-form-urlencoded";
};

std::string url_encode(const std::string &value);
FormSubmission build_form_submission(const Document &doc, int form_index,
                                     int submit_control = -1);
std::string build_form_data(const Document &doc, int form_index, int submit_control = -1);
