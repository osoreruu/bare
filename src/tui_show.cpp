#include "tui.h"
#include "bookmarks.h"
#include "config.h"
#include "download.h"
#include "forms.h"
#include "history.h"
#include "tui_dialogs.h"
#include "tui_input.h"
#include "tui_layout.h"
#include "tui_render.h"
#include "tui_text.h"
#include <ncurses.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace tui_detail;

namespace {

TuiAction makeAction(TuiActionType type, std::string target = {},
                     bool is_address = false, std::string filename = {}) {
	TuiAction action;
	action.type = type;
	action.target = std::move(target);
	action.is_address = is_address;
	action.filename = std::move(filename);
	return action;
}

} // namespace

TuiAction Tui::show(Document &doc, const std::string &url, const std::string &fragment,
                    Bookmarks &bookmarks, History &history, Config &config) {
	Document &page = doc;
	auto contentWidth = [&]() {
		int width = COLS;
		if (config.page_width > 0) {
			width = std::min(width, config.page_width);
		}
		return std::max(1, width);
	};
	Layout layout = buildLayout(page, contentWidth(), config.tab_width);
	int top = 0;
	int selected = -1;
	std::string notice = notice_;
	notice_.clear();

	const int link_count = static_cast<int>(page.links.size());

	std::vector<std::pair<size_t, int>> selectable_entries;
	for (size_t i = 0; i < page.links.size(); ++i) {
		selectable_entries.push_back({page.links[i].start, static_cast<int>(i)});
	}
	for (size_t i = 0; i < page.controls.size(); ++i) {
		const FormControl &control = page.controls[i];
		if (control.disabled || control.type == ControlType::Hidden ||
		    control.type == ControlType::Reset) {
			continue;
		}
		selectable_entries.push_back({control.start, link_count + static_cast<int>(i)});
	}
	std::sort(selectable_entries.begin(), selectable_entries.end(),
	          [](const auto &a, const auto &b) {
		          if (a.first != b.first) {
			          return a.first < b.first;
		          }
		          return a.second < b.second;
	          });

	std::vector<int> selectable;
	selectable.reserve(selectable_entries.size());
	for (const auto &entry : selectable_entries) {
		selectable.push_back(entry.second);
	}
	if (!selectable.empty()) {
		selected = selectable.front();
	}

	auto isControlId = [&](int id) {
		return id >= link_count;
	};
	auto controlIndexOf = [&](int id) {
		return id - link_count;
	};

	auto viewHeight = []() {
		return std::max(1, LINES - 1);
	};

	auto clampTop = [&]() {
		int max_top = std::max(0, static_cast<int>(layout.lines.size()) - viewHeight());
		top = std::min(std::max(0, top), max_top);
	};

	auto lineForAnchor = [&](const std::string &name) -> int {
		if (name.empty()) {
			return 0;
		}
		for (const Anchor &anchor : page.anchors) {
			if (anchor.name != name) {
				continue;
			}
			int line = 0;
			for (size_t i = 0; i < layout.line_starts.size(); ++i) {
				if (layout.line_starts[i] <= anchor.position) {
					line = static_cast<int>(i);
				} else {
					break;
				}
			}
			return line;
		}
		return -1;
	};

	auto jumpToAnchor = [&](const std::string &name) -> bool {
		int line = lineForAnchor(name);
		if (line < 0) {
			return false;
		}
		top = line;
		clampTop();
		return true;
	};

	auto lineForSelection = [&](int id) -> int {
		if (id < 0) {
			return -1;
		}
		const bool control = isControlId(id);
		const int target = control ? controlIndexOf(id) : id;
		for (size_t line_index = 0; line_index < layout.lines.size(); ++line_index) {
			const VisualLine &line = layout.lines[line_index];
			if (control) {
				for (int value : line.control_ids) {
					if (value == target) {
						return static_cast<int>(line_index);
					}
				}
			} else {
				for (int value : line.link_ids) {
					if (value == target) {
						return static_cast<int>(line_index);
					}
				}
			}
		}
		return -1;
	};

	auto ensureSelectedVisible = [&]() {
		int line = lineForSelection(selected);
		if (line < 0) {
			return;
		}
		if (line < top) {
			top = line;
		} else if (line >= top + viewHeight()) {
			top = line - viewHeight() + 1;
		}
		clampTop();
	};

	auto moveSelection = [&](int direction) {
		if (selectable.empty()) {
			return;
		}
		auto it = std::find(selectable.begin(), selectable.end(), selected);
		int pos = it == selectable.end() ? 0 : static_cast<int>(it - selectable.begin());
		pos = (pos + direction + static_cast<int>(selectable.size())) % static_cast<int>(selectable.size());
		selected = selectable[static_cast<size_t>(pos)];
		ensureSelectedVisible();
	};

	auto refreshLayout = [&]() {
		layout = buildLayout(page, contentWidth(), config.tab_width);
		clampTop();
	};

	auto reindexSelectable = [&]() {
		selectable_entries.clear();
		for (size_t i = 0; i < page.links.size(); ++i) {
			selectable_entries.push_back({page.links[i].start, static_cast<int>(i)});
		}
		for (size_t i = 0; i < page.controls.size(); ++i) {
			const FormControl &control = page.controls[i];
			if (control.disabled || control.type == ControlType::Hidden ||
			    control.type == ControlType::Reset) {
				continue;
			}
			selectable_entries.push_back({control.start, link_count + static_cast<int>(i)});
		}
		std::sort(selectable_entries.begin(), selectable_entries.end(),
		          [](const auto &a, const auto &b) {
			          if (a.first != b.first) {
				          return a.first < b.first;
			          }
			          return a.second < b.second;
		          });
		selectable.clear();
		for (const auto &entry : selectable_entries) {
			selectable.push_back(entry.second);
		}
	};

	auto activateControl = [&](int control_index) -> bool {
		if (control_index < 0 || static_cast<size_t>(control_index) >= page.controls.size()) {
			return false;
		}
		FormControl &control = page.controls[static_cast<size_t>(control_index)];
		switch (control.type) {
		case ControlType::Text:
		case ControlType::Password:
		case ControlType::Textarea: {
			std::string label = control.name.empty() ? "Value: " : control.name + ": ";
			bool cancelled = false;
			bool mask = control.type == ControlType::Password;
			std::string value = tuiPromptInput(label, control.value, &cancelled, mask, has_colors_);
			if (cancelled) {
				return false;
			}
			control.value = value;
			refreshLayout();
			return true;
		}
		case ControlType::Checkbox:
			control.checked = !control.checked;
			refreshLayout();
			return true;
		case ControlType::Radio:
			for (FormControl &other : page.controls) {
				if (other.type == ControlType::Radio && other.form == control.form &&
				    other.name == control.name) {
					other.checked = false;
				}
			}
			control.checked = true;
			refreshLayout();
			return true;
		case ControlType::Select:
			if (!control.options.empty()) {
				if (control.multiple) {
					std::vector<int> chosen = control.selected_indices;
					std::string title = control.name.empty()
						? "Select options"
						: "Select: " + control.name;
					if (tuiMultiSelect(title, control.option_labels, chosen,
					                   has_colors_)) {
						control.selected_indices = std::move(chosen);
						refreshLayout();
					}
				} else {
					control.selected = (control.selected + 1) %
						static_cast<int>(control.options.size());
					refreshLayout();
				}
			}
			return true;
		default:
			return false;
		}
	};

	if (!fragment.empty()) {
		jumpToAnchor(fragment);
	}

	while (true) {
		clampTop();
		int content_left = std::max(0, (COLS - contentWidth()) / 2);
		RenderOptions render_options;
		render_options.underline_links = config.underline_links;
		render_options.status_hints = config.status_hints;
		tuiRenderPage(page, layout, top, selected, link_count, notice, url,
		              has_colors_, render_options, content_left);

		wint_t ch = 0;
		if (get_wch(&ch) == ERR) {
			return makeAction(TuiActionType::Quit);
		}
		notice.clear();

		if (ch == KEY_RESIZE) {
			refreshLayout();
			continue;
		}
		if (ch == KEY_UP || ch == L'k') {
			top = std::max(0, top - 1);
			continue;
		}
		if (ch == KEY_DOWN || ch == L'j') {
			++top;
			clampTop();
			continue;
		}
		if (ch == KEY_PPAGE) {
			top = std::max(0, top - viewHeight());
			continue;
		}
		if (ch == KEY_NPAGE) {
			top += viewHeight();
			clampTop();
			continue;
		}
		if (ch == KEY_HOME) {
			top = 0;
			continue;
		}
		if (ch == KEY_END || ch == L'G') {
			top = std::max(0, static_cast<int>(layout.lines.size()) - viewHeight());
			clampTop();
			continue;
		}
		if (ch == L'\t' || ch == KEY_RIGHT) {
			moveSelection(1);
			continue;
		}
		if (ch == KEY_BTAB || ch == KEY_LEFT) {
			moveSelection(-1);
			continue;
		}
		if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
			return makeAction(TuiActionType::Back);
		}
		if (ch == L'q' || ch == L'Q') {
			return makeAction(TuiActionType::Quit);
		}
		if (ch == L'm') {
			if (bookmarks.add(url)) {
				notice = "Bookmark added";
			} else if (!bookmarks.lastError().empty()) {
				notice = "Bookmark not saved: " + bookmarks.lastError();
			} else {
				notice = "Already bookmarked";
			}
			continue;
		}
		if (ch == L'b') {
			if (bookmarks.items().empty()) {
				notice = "No bookmarks. Press m to add current page.";
				continue;
			}
			std::string target = tuiBrowseList(
				"Bookmarks",
				[&]() -> const std::vector<std::string> & { return bookmarks.items(); },
				[&](size_t index) -> std::string {
					if (bookmarks.remove(index)) {
						return {};
					}
					return bookmarks.lastError().empty()
						? "Failed to remove bookmark"
						: "Bookmark not saved: " + bookmarks.lastError();
				},
				has_colors_);
			if (!target.empty()) {
				return makeAction(TuiActionType::Open, target, true);
			}
			continue;
		}
		if (ch == L'h') {
			if (history.items().empty()) {
				notice = "History is empty.";
				continue;
			}
			std::string target = tuiBrowseList(
				"History",
				[&]() -> const std::vector<std::string> & { return history.items(); },
				[&](size_t index) -> std::string {
					if (history.remove(index)) {
						return {};
					}
					return history.lastError().empty()
						? "Failed to remove history entry"
						: "History not saved: " + history.lastError();
				},
				has_colors_);
			if (!target.empty()) {
				return makeAction(TuiActionType::Open, target, true);
			}
			continue;
		}
		if (ch == L'o') {
			if (configScreen(config)) {
				applyTheme(config);
				refreshLayout();
				history.setEnabled(config.save_history);
				if (!history.setLimit(static_cast<size_t>(config.history_limit))) {
					notice = "Settings saved, but history not saved: " +
						history.lastError();
				} else {
					notice = "Settings saved";
				}
			}
			continue;
		}
		if (ch == L'g') {
			std::string target = tuiPromptInput("Go to URL: ", {}, nullptr, false, has_colors_);
			if (!target.empty()) {
				return makeAction(TuiActionType::Open, target, true);
			}
			continue;
		}
		if (ch == L'd' || ch == L'D') {
			std::string target = url;
			bool is_address = true;
			if (ch == L'd' && selected >= 0 && selected < link_count &&
			    static_cast<size_t>(selected) < page.links.size()) {
				const Link &link = page.links[static_cast<size_t>(selected)];
				if (!link.href.empty() && link.href.rfind("javascript:", 0) != 0 &&
				    link.href[0] != '#') {
					target = link.href;
					is_address = false;
				}
			}
			std::string suggestion = suggested_filename(target);
			if (!config.download_dir.empty()) {
				suggestion = config.download_dir;
				if (suggestion.back() != '/') {
					suggestion.push_back('/');
				}
				suggestion += suggested_filename(target);
			}
			std::string filename = tuiPromptInput("Download to: ", suggestion, nullptr, false, has_colors_);
			if (!filename.empty()) {
				return makeAction(TuiActionType::Download, target, is_address, filename);
			}
			continue;
		}
		if (ch == L'\n' || ch == L'\r' || ch == KEY_ENTER) {
			if (selected < 0) {
				continue;
			}
			if (isControlId(selected)) {
				int control_index = controlIndexOf(selected);
				if (control_index >= 0 &&
				    static_cast<size_t>(control_index) < page.controls.size()) {
					FormControl &control = page.controls[static_cast<size_t>(control_index)];
					if (control.type == ControlType::Submit) {
						int form_index = control.form;
						if (form_index < 0 || static_cast<size_t>(form_index) >= page.forms.size()) {
							notice = "This button is not attached to a form.";
							continue;
						}
						TuiAction action;
						action.type = TuiActionType::Submit;
						action.target = page.forms[static_cast<size_t>(form_index)].action;
						FormSubmission submission =
							build_form_submission(page, form_index, control_index);
						action.body = std::move(submission.body);
						action.content_type = std::move(submission.content_type);
						action.post =
							page.forms[static_cast<size_t>(form_index)].method == "post";
						action.form_index = form_index;
						action.control_index = control_index;
						return action;
					}
					if (control.type == ControlType::Button) {
						notice = "Button has no action";
						continue;
					}
					activateControl(control_index);
					reindexSelectable();
				}
				continue;
			}
			if (static_cast<size_t>(selected) >= page.links.size()) {
				continue;
			}
			const Link &link = page.links[static_cast<size_t>(selected)];
			if (link.href.empty() || link.href.rfind("javascript:", 0) == 0) {
				continue;
			}
			if (link.href[0] == '#') {
				jumpToAnchor(link.href.substr(1));
				continue;
			}
			return makeAction(TuiActionType::Open, link.href);
		}
	}
}
