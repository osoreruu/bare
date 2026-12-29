#include "tui_layout.h"
#include <algorithm>
#include <string>
#include <vector>

namespace tui_detail {

std::wstring formatControl(const Document &doc, int index) {
	const FormControl &control = doc.controls[static_cast<size_t>(index)];
	if (control.type == ControlType::Checkbox) {
		return control.checked ? L"[x]" : L"[ ]";
	}
	if (control.type == ControlType::Radio) {
		return control.checked ? L"(*)" : L"( )";
	}

	std::wstring result;
	result.push_back(L'[');
	int inner = std::max(0, control.width);
	if (control.type == ControlType::Submit ||
	    control.type == ControlType::Reset ||
	    control.type == ControlType::Button) {
		inner = displayWidth(control.label);
	}
	switch (control.type) {
	case ControlType::Text:
		result += fitText(control.value, inner, false);
		break;
	case ControlType::Textarea: {
		std::string value = control.value;
		for (char &c : value) {
			if (c == '\n' || c == '\r' || c == '\t') {
				c = ' ';
			}
		}
		result += fitText(value, inner, false);
		break;
	}
	case ControlType::Password:
		result += fitText(control.value, inner, true);
		break;
	case ControlType::Select: {
		std::string label;
		if (control.multiple) {
			for (int selected : control.selected_indices) {
				if (selected < 0 ||
				    static_cast<size_t>(selected) >= control.option_labels.size()) {
					continue;
				}
				if (!label.empty()) {
					label += ", ";
				}
				label += control.option_labels[static_cast<size_t>(selected)];
			}
			if (label.empty()) {
				label = "(none)";
			}
		} else if (control.selected >= 0 &&
		           static_cast<size_t>(control.selected) < control.option_labels.size()) {
			label = control.option_labels[static_cast<size_t>(control.selected)];
		}
		result += fitText(label, inner, false);
		break;
	}
	case ControlType::Submit:
	case ControlType::Reset:
	case ControlType::Button:
		result += fitText(control.label, inner, false);
		break;
	default:
		result += fitText({}, inner, false);
		break;
	}
	result.push_back(L']');
	return result;
}

Layout buildLayout(const Document &doc, int screen_width, int tab_width) {
	Layout layout;
	const int width = std::max(1, screen_width);
	const int tab_size = std::clamp(tab_width, 1, 16);

	std::vector<int> link_at(doc.text.size(), -1);
	for (size_t index = 0; index < doc.links.size(); ++index) {
		const Link &link = doc.links[index];
		size_t from = std::min(link.start, doc.text.size());
		size_t to = std::min(link.end, doc.text.size());
		for (size_t pos = from; pos < to; ++pos) {
			link_at[pos] = static_cast<int>(index);
		}
	}

	std::vector<int> control_at(doc.text.size(), -1);
	for (size_t index = 0; index < doc.controls.size(); ++index) {
		const FormControl &control = doc.controls[index];
		if (control.end <= control.start) {
			continue;
		}
		size_t from = std::min(control.start, doc.text.size());
		size_t to = std::min(control.end, doc.text.size());
		for (size_t pos = from; pos < to; ++pos) {
			control_at[pos] = static_cast<int>(index);
		}
	}

	VisualLine current;
	size_t current_start = 0;
	int current_width = 0;

	auto flushLine = [&](size_t next_start) {
		layout.lines.push_back(current);
		layout.line_starts.push_back(current_start);
		current = VisualLine{};
		current_width = 0;
		current_start = next_start;
	};

	auto appendChar = [&](wchar_t c, int link_id, int control_id, size_t byte_pos, int width_add) {
		if (current_width > 0 && current_width + width_add > width) {
			flushLine(byte_pos);
		}
		if (current.text.empty()) {
			current_start = byte_pos;
		}
		current.text.push_back(c);
		current.link_ids.push_back(link_id);
		current.control_ids.push_back(control_id);
		current_width += width_add;
	};

	for (size_t pos = 0; pos < doc.text.size();) {
		int control_id = control_at[pos];
		if (control_id >= 0 &&
		    pos == doc.controls[static_cast<size_t>(control_id)].start) {
			std::wstring token = formatControl(doc, control_id);
			for (wchar_t c : token) {
				appendChar(c, -1, control_id, pos, charWidth(c));
			}
			pos = std::min(doc.controls[static_cast<size_t>(control_id)].end, doc.text.size());
			continue;
		}

		DecodedChar decoded = decodeUtf8(doc.text, pos);
		wchar_t c = decoded.value;
		int link_id = link_at[pos];

		if (c == L'\n') {
			flushLine(pos + decoded.length);
			pos += decoded.length;
			continue;
		}
		if (c == L'\r') {
			pos += decoded.length;
			continue;
		}
		if (c == L'\t') {
			int spaces = tab_size - (current_width % tab_size);
			for (int i = 0; i < spaces; ++i) {
				appendChar(L' ', link_id, -1, pos, 1);
			}
			pos += decoded.length;
			continue;
		}

		appendChar(c, link_id, -1, pos, charWidth(c));
		pos += decoded.length;
	}

	if (!current.text.empty() || layout.lines.empty()) {
		flushLine(doc.text.size());
	}
	return layout;
}

} // namespace tui_detail
