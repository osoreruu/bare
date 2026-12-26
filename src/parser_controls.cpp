#include "parser_internal.h"

namespace parser_detail {

int Extractor::currentForm() const {
	return form_stack.empty() ? -1 : form_stack.back();
}

void Extractor::addControl(FormControl control, const std::string &placeholder) {
	flushSpace();
	control.start = out.size();
	raw(placeholder);
	control.end = out.size();
	controls.push_back(std::move(control));
}

void Extractor::collectOptions(lxb_dom_node_t *node, FormControl &control, bool &found_selected) {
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
			control.options.push_back(value);
			control.option_labels.push_back(label);
			if (!found_selected && hasAttribute(child, "selected")) {
				control.selected = static_cast<int>(control.options.size()) - 1;
				found_selected = true;
			}
		} else if (name == "optgroup") {
			collectOptions(child, control, found_selected);
		}
	}
}

void Extractor::handleInput(lxb_dom_node_t *node) {
	std::string type = lower(attribute(node, "type"));
	if (type.empty()) {
		type = "text";
	}

	FormControl control;
	control.form = currentForm();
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
	control.form = currentForm();
	control.name = attribute(node, "name");
	control.value = cleanText(nodeText(node));
	control.disabled = hasAttribute(node, "disabled");
	control.width = 30;
	addControl(std::move(control), "[" + std::string(30, ' ') + "]");
}

void Extractor::handleSelect(lxb_dom_node_t *node) {
	FormControl control;
	control.type = ControlType::Select;
	control.form = currentForm();
	control.name = attribute(node, "name");
	control.disabled = hasAttribute(node, "disabled");
	bool found_selected = false;
	collectOptions(node, control, found_selected);
	control.width = 20;
	addControl(std::move(control), "[" + std::string(20, ' ') + "]");
}

std::string Extractor::descendantAlt(lxb_dom_node_t *node) const {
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
		std::string nested = descendantAlt(child);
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
	control.form = currentForm();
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
		label = descendantAlt(node);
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
