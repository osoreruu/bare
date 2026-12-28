#include "parser_internal.h"

namespace parser_detail {

int Extractor::currentForm() const {
	return form_stack.empty() ? -1 : form_stack.back();
}

int Extractor::controlForm(lxb_dom_node_t *node) const {
	if (hasAttribute(node, "form")) {
		std::string id = attribute(node, "form");
		if (id.empty()) {
			return -1;
		}
		auto it = form_ids.find(id);
		return it == form_ids.end() ? -1 : it->second;
	}
	return currentForm();
}

void Extractor::addControl(FormControl control, const std::string &placeholder) {
	flushSpace();
	control.start = out.size();
	raw(placeholder);
	control.end = out.size();
	controls.push_back(std::move(control));
}

void Extractor::collectOptions(lxb_dom_node_t *node, FormControl &control, bool &found_selected, int depth) {
	if (depth > max_depth) {
		return;
	}
	for (lxb_dom_node_t *child = node->first_child; child != nullptr; child = child->next) {
		if (child->type != LXB_DOM_NODE_TYPE_ELEMENT) {
			continue;
		}
		std::string name = nodeName(child);
		if (name == "option") {
			std::string label = cleanText(nodeText(child));
			std::string value = attribute(child, "value");
			if (value.empty()) {
				value = label;
			}
			int option_index = static_cast<int>(control.options.size());
			control.options.push_back(value);
			control.option_labels.push_back(label);
			if (hasAttribute(child, "selected")) {
				if (control.multiple) {
					control.selected_indices.push_back(option_index);
				} else if (!found_selected) {
					control.selected = option_index;
					found_selected = true;
				}
			}
		} else if (name == "optgroup") {
			collectOptions(child, control, found_selected, depth + 1);
		}
	}
}

void Extractor::handleInput(lxb_dom_node_t *node) {
	std::string type = lower(attribute(node, "type"));
	if (type.empty()) {
		type = "text";
	}

	FormControl control;
	control.form = controlForm(node);
	control.name = attribute(node, "name");
	control.value = attribute(node, "value");
	control.disabled = hasAttribute(node, "disabled");

	if (type == "hidden") {
		control.type = ControlType::Hidden;
		controls.push_back(std::move(control));
		return;
	}

	if (type == "checkbox" || type == "radio") {
		control.type = type == "checkbox" ? ControlType::Checkbox : ControlType::Radio;
		control.checked = hasAttribute(node, "checked");
		if (control.value.empty()) {
			control.value = "on";
		}
		control.width = 1;
		std::string placeholder;
		if (type == "checkbox") {
			placeholder = control.checked ? "[x]" : "[ ]";
		} else {
			placeholder = control.checked ? "(*)" : "( )";
		}
		addControl(std::move(control), placeholder);
		return;
	}

	if (oneOf(type, {"submit", "button", "reset", "image"})) {
		control.type = type == "reset" ? ControlType::Reset
			: type == "button" ? ControlType::Button
			: ControlType::Submit;
		std::string label = control.value;
		if (label.empty()) {
			label = attribute(node, "alt");
		}
		if (label.empty()) {
			label = attribute(node, "aria-label");
		}
		if (label.empty()) {
			label = attribute(node, "title");
		}
		if (label.empty()) {
			label = type == "reset" ? "Reset" : type == "button" ? "Button" : "Submit";
		}
		control.label = label;
		if (control.value.empty()) {
			control.value = label;
		}
		control.width = displayWidth(label);
		addControl(std::move(control), "[" + label + "]");
		return;
	}

	control.type = type == "password" ? ControlType::Password : ControlType::Text;
	int width = parseSize(attribute(node, "size"), 20);
	width = std::min(60, std::max(4, width));
	control.width = width;
	addControl(std::move(control), "[" + std::string(static_cast<size_t>(width), ' ') + "]");
}

void Extractor::handleTextarea(lxb_dom_node_t *node) {
	FormControl control;
	control.type = ControlType::Textarea;
	control.form = controlForm(node);
	control.name = attribute(node, "name");
	std::string raw = nodeText(node);
	std::string value;
	value.reserve(raw.size());
	for (size_t i = 0; i < raw.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(raw[i]);
		if (c == '\r') {
			if (i + 1 < raw.size() && raw[i + 1] == '\n') {
				++i;
			}
			value.push_back('\n');
			continue;
		}
		if (c == '\n' || c == '\t') {
			value.push_back(static_cast<char>(c));
			continue;
		}
		if (c < 0x20 || c == 0x7F) {
			continue;
		}
		if (c == 0xC2 && i + 1 < raw.size()) {
			unsigned char next = static_cast<unsigned char>(raw[i + 1]);
			if (next >= 0x80 && next <= 0x9F) {
				++i;
				continue;
			}
		}
		value.push_back(static_cast<char>(c));
	}
	if (!value.empty() && value[0] == '\n') {
		value.erase(0, 1);
	}
	control.value = std::move(value);
	control.disabled = hasAttribute(node, "disabled");
	control.width = 30;
	addControl(std::move(control), "[" + std::string(30, ' ') + "]");
}

void Extractor::handleSelect(lxb_dom_node_t *node) {
	FormControl control;
	control.type = ControlType::Select;
	control.form = controlForm(node);
	control.name = attribute(node, "name");
	control.disabled = hasAttribute(node, "disabled");
	control.multiple = hasAttribute(node, "multiple");
	bool found_selected = false;
	collectOptions(node, control, found_selected, 1);
	control.width = 20;
	addControl(std::move(control), "[" + std::string(20, ' ') + "]");
}

std::string Extractor::descendantAlt(lxb_dom_node_t *node, int depth) const {
	if (depth > max_depth) {
		return {};
	}
	for (lxb_dom_node_t *child = node->first_child; child != nullptr; child = child->next) {
		if (child->type != LXB_DOM_NODE_TYPE_ELEMENT) {
			continue;
		}
		std::string value = attribute(child, "alt");
		if (value.empty()) {
			value = attribute(child, "aria-label");
		}
		if (value.empty()) {
			value = attribute(child, "title");
		}
		if (!value.empty()) {
			return cleanText(value);
		}
		std::string nested = descendantAlt(child, depth + 1);
		if (!nested.empty()) {
			return nested;
		}
	}
	return {};
}

void Extractor::handleButton(lxb_dom_node_t *node) {
	std::string type = lower(attribute(node, "type"));
	if (type.empty()) {
		type = "submit";
	}
	if (!oneOf(type, {"submit", "reset", "button"})) {
		type = "submit";
	}

	FormControl control;
	control.type = type == "reset" ? ControlType::Reset
		: type == "button" ? ControlType::Button
		: ControlType::Submit;
	control.form = controlForm(node);
	control.name = attribute(node, "name");
	control.value = attribute(node, "value");
	control.disabled = hasAttribute(node, "disabled");

	std::string label = cleanText(nodeText(node));
	if (label.empty()) {
		label = control.value;
	}
	if (label.empty()) {
		label = attribute(node, "aria-label");
	}
	if (label.empty()) {
		label = attribute(node, "title");
	}
	if (label.empty()) {
		label = descendantAlt(node, 1);
	}
	if (label.empty()) {
		label = type == "reset" ? "Reset" : type == "button" ? "Button" : "Submit";
	}
	control.label = label;
	if (control.value.empty()) {
		control.value = label;
	}
	control.width = displayWidth(label);
	addControl(std::move(control), "[" + label + "]");
}


} // namespace parser_detail
