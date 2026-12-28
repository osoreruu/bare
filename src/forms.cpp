#include "forms.h"
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

struct FormField {
	std::string name;
	std::string value;
};

bool is_unreserved(unsigned char c) {
	return (c >= 'A' && c <= 'Z') ||
	       (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9') ||
	       c == '-' || c == '_' || c == '.' || c == '~';
}

void appendPair(std::string &result, const std::string &name, const std::string &value) {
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

std::vector<FormField> collectFields(const Document &doc, int form_index, int submit_control) {
	std::vector<FormField> fields;
	for (size_t i = 0; i < doc.controls.size(); ++i) {
		const FormControl &control = doc.controls[i];
		if (control.form != form_index || control.disabled || control.name.empty()) {
			continue;
		}

		switch (control.type) {
		case ControlType::Hidden:
		case ControlType::Text:
		case ControlType::Password:
		case ControlType::Textarea:
			fields.push_back({control.name, control.value});
			break;
		case ControlType::Checkbox:
		case ControlType::Radio:
			if (control.checked) {
				fields.push_back({control.name, control.value.empty() ? "on" : control.value});
			}
			break;
		case ControlType::Select:
			if (control.multiple) {
				for (int selected : control.selected_indices) {
					if (selected >= 0 &&
					    static_cast<size_t>(selected) < control.options.size()) {
						fields.push_back({control.name, control.options[static_cast<size_t>(selected)]});
					}
				}
			} else if (control.selected >= 0 &&
			           static_cast<size_t>(control.selected) < control.options.size()) {
				fields.push_back({control.name, control.options[static_cast<size_t>(control.selected)]});
			}
			break;
		case ControlType::Submit:
			if (static_cast<int>(i) == submit_control) {
				fields.push_back({control.name, control.value});
			}
			break;
		case ControlType::Reset:
		case ControlType::Button:
			break;
		}
	}
	return fields;
}

std::string encodeUrlEncoded(const std::vector<FormField> &fields) {
	std::string result;
	for (const FormField &field : fields) {
		appendPair(result, field.name, field.value);
	}
	return result;
}

std::string encodeTextPlain(const std::vector<FormField> &fields) {
	std::string result;
	for (const FormField &field : fields) {
		result += field.name;
		result.push_back('=');
		result += field.value;
		result += "\r\n";
	}
	return result;
}

std::string escapeMultipartName(const std::string &name) {
	std::string result;
	result.reserve(name.size());
	for (char c : name) {
		if (c == '\r') {
			result += "%0D";
		} else if (c == '\n') {
			result += "%0A";
		} else if (c == '"') {
			result += "%22";
		} else {
			result.push_back(c);
		}
	}
	return result;
}

std::string makeBoundary() {
	std::random_device random;
	uint64_t first = (static_cast<uint64_t>(random()) << 32U) ^
		static_cast<uint64_t>(random());
	uint64_t second = (static_cast<uint64_t>(random()) << 32U) ^
		static_cast<uint64_t>(random());
	char buffer[80];
	std::snprintf(buffer, sizeof(buffer), "----BareBoundary%016llx%016llx",
	              static_cast<unsigned long long>(first),
	              static_cast<unsigned long long>(second));
	return buffer;
}

FormSubmission encodeMultipart(const std::vector<FormField> &fields) {
	std::string boundary = makeBoundary();
	std::string body;
	for (const FormField &field : fields) {
		body += "--";
		body += boundary;
		body += "\r\n";
		body += "Content-Disposition: form-data; name=\"";
		body += escapeMultipartName(field.name);
		body += "\"\r\n\r\n";
		body += field.value;
		body += "\r\n";
	}
	body += "--";
	body += boundary;
	body += "--\r\n";

	FormSubmission submission;
	submission.body = std::move(body);
	submission.content_type = "multipart/form-data; boundary=" + boundary;
	return submission;
}

} // namespace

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

FormSubmission build_form_submission(const Document &doc, int form_index,
                                     int submit_control) {
	std::vector<FormField> fields = collectFields(doc, form_index, submit_control);

	std::string method = "get";
	std::string enctype = "application/x-www-form-urlencoded";
	if (form_index >= 0 && static_cast<size_t>(form_index) < doc.forms.size()) {
		const Form &form = doc.forms[static_cast<size_t>(form_index)];
		method = form.method;
		enctype = form.enctype;
	}

	FormSubmission submission;
	if (method != "post") {
		submission.body = encodeUrlEncoded(fields);
		submission.content_type = "application/x-www-form-urlencoded";
		return submission;
	}
	if (enctype == "multipart/form-data") {
		return encodeMultipart(fields);
	}
	if (enctype == "text/plain") {
		submission.body = encodeTextPlain(fields);
		submission.content_type = "text/plain";
		return submission;
	}
	submission.body = encodeUrlEncoded(fields);
	submission.content_type = "application/x-www-form-urlencoded";
	return submission;
}

std::string build_form_data(const Document &doc, int form_index, int submit_control) {
	return build_form_submission(doc, form_index, submit_control).body;
}
