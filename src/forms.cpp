#include "forms.h"
#include <cstdio>
#include <string>

static bool is_unreserved(unsigned char c) {
	return (c >= 'A' && c <= 'Z') ||
	       (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9') ||
	       c == '-' || c == '_' || c == '.' || c == '~';
}

std::string url_encode(const std::string &value) {
	std::string result;
	result.reserve(value.size() * 3);
	for (unsigned char c : value) {
		if (is_unreserved(c)) {
			result.push_back(static_cast<char>(c));
		} else {
			char buffer[4];
			std::snprintf(buffer, sizeof(buffer), "%%%02X", static_cast<unsigned>(c));
			result += buffer;
		}
	}
	return result;
}

static void appendPair(std::string &result, const std::string &name, const std::string &value) {
	if (name.empty()) {
		return;
	}
	if (!result.empty()) {
		result.push_back('&');
	}
	result += url_encode(name);
	result.push_back('=');
	result += url_encode(value);
}

std::string build_form_data(const Document &doc, int form_index, int submit_control) {
	std::string result;

	for (size_t i = 0; i < doc.controls.size(); ++i) {
		const FormControl &control = doc.controls[i];
		if (control.form != form_index || control.disabled) {
			continue;
		}

		switch (control.type) {
		case ControlType::Hidden:
		case ControlType::Text:
		case ControlType::Password:
		case ControlType::Textarea:
			appendPair(result, control.name, control.value);
			break;
		case ControlType::Checkbox:
		case ControlType::Radio:
			if (control.checked) {
				appendPair(result, control.name, control.value.empty() ? "on" : control.value);
			}
			break;
		case ControlType::Select:
			if (control.selected >= 0 && static_cast<size_t>(control.selected) < control.options.size()) {
				appendPair(result, control.name, control.options[static_cast<size_t>(control.selected)]);
			}
			break;
		case ControlType::Submit:
			if (static_cast<int>(i) == submit_control) {
				appendPair(result, control.name, control.value);
			}
			break;
		case ControlType::Reset:
		case ControlType::Button:
			break;
		}
	}
	return result;
}
