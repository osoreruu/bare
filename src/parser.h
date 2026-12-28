#pragma once
#include <cstddef>
#include <string>
#include <vector>

struct Link {
	size_t start = 0;
	size_t end = 0;
	std::string href;
};

struct Anchor {
	std::string name;
	size_t position = 0;
};

enum class ControlType {
	Text,
	Password,
	Textarea,
	Checkbox,
	Radio,
	Select,
	Submit,
	Reset,
	Button,
	Hidden
};

struct FormControl {
	ControlType type = ControlType::Text;
	int form = -1;
	std::string name;
	std::string value;
	std::string label;
	bool checked = false;
	bool disabled = false;
	bool multiple = false;
	std::vector<std::string> options;
	std::vector<std::string> option_labels;
	std::vector<int> selected_indices;
	int selected = 0;
	size_t start = 0;
	size_t end = 0;
	int width = 0;
};

struct Form {
	std::string action;
	std::string method = "get";
	std::string enctype = "application/x-www-form-urlencoded";
};

struct Document {
	std::string text;
	std::vector<Link> links;
	std::vector<Anchor> anchors;
	std::vector<Form> forms;
	std::vector<FormControl> controls;
};

Document parse_document(const char *raw_bytes, size_t html_len);
std::string parser(const char *raw_bytes, size_t html_len);
