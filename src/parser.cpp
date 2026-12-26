#include "parser.h"
#include <lexbor/html/parser.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

class Extractor {
public:
	Document &doc;

	Extractor(Document &document) : doc(document) {}

	void walkChildren(lxb_dom_node_t *node) {
		if (node == nullptr) {
			return;
		}
		for (lxb_dom_node_t *child = node->first_child; child != nullptr; child = child->next) {
			walk(child);
		}
	}

	void finish() {
		space = false;
		trimTrailingSpaces();
		while (!doc.text.empty() && doc.text.back() == '\n') {
			doc.text.pop_back();
		}
		doc.text.push_back('\n');

		std::vector<Link> valid;
		for (Link &link : doc.links) {
			if (link.end > link.start) {
				valid.push_back(std::move(link));
			}
		}
		doc.links = std::move(valid);
	}

private:
	std::string &out = doc.text;
	std::vector<Link> &links = doc.links;
	std::vector<Anchor> &anchors = doc.anchors;

	bool line_start = true;
	bool space = false;
	bool pre = false;
	std::vector<int> lists; // -1 = ul, >= 0 = счётчик ol
	std::vector<int> table_cells;
	std::vector<size_t> open_links;

	static bool oneOf(std::string_view tag, std::initializer_list<std::string_view> set) {
		return std::find(set.begin(), set.end(), tag) != set.end();
	}

	static std::string lower(std::string_view value) {
		std::string result(value);
		for (char &c : result) {
			if (c >= 'A' && c <= 'Z') {
				c = static_cast<char>(c - 'A' + 'a');
			}
		}
		return result;
	}

	static std::string attribute(lxb_dom_node_t *node, const char *name) {
		size_t len = 0;
		const lxb_char_t *value = lxb_dom_element_get_attribute(
			lxb_dom_interface_element(node),
			reinterpret_cast<const lxb_char_t *>(name),
			std::strlen(name),
			&len);
		if (value == nullptr || len == 0) {
			return {};
		}
		return std::string(reinterpret_cast<const char *>(value), len);
	}

	static bool hasAttribute(lxb_dom_node_t *node, const char *name) {
		return lxb_dom_element_has_attribute(
			lxb_dom_interface_element(node),
			reinterpret_cast<const lxb_char_t *>(name),
			std::strlen(name));
	}

	static bool isHidden(lxb_dom_node_t *node) {
		if (hasAttribute(node, "hidden") || lower(attribute(node, "aria-hidden")) == "true") {
			return true;
		}
		std::string style = lower(attribute(node, "style"));
		style.erase(std::remove_if(style.begin(), style.end(), [](unsigned char c) {
			return c == ' ' || c == '\t' || c == '\n' || c == '\r';
		}), style.end());
		return style.find("display:none") != std::string::npos ||
		       style.find("visibility:hidden") != std::string::npos;
	}

	void trimTrailingSpaces() {
		while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) {
			out.pop_back();
		}
		if (out.empty() || out.back() == '\n') {
			line_start = true;
		}
	}

	void flushSpace() {
		if (space && !line_start && !out.empty() && out.back() != ' ' && out.back() != '\n') {
			out.push_back(' ');
		}
		space = false;
	}

	void raw(std::string_view text) {
		if (text.empty()) {
			return;
		}
		out.append(text);
		line_start = out.back() == '\n';
	}

	void inlineRaw(std::string_view text) {
		if (text.empty()) {
			return;
		}
		flushSpace();
		raw(text);
	}

	void gap(int wanted) {
		space = false;
		trimTrailingSpaces();
		if (out.empty()) {
			line_start = true;
			return;
		}

		size_t have = 0;
		while (out.size() > have && out[out.size() - 1 - have] == '\n') {
			++have;
		}
		if (have < static_cast<size_t>(wanted)) {
			out.append(static_cast<size_t>(wanted) - have, '\n');
		} else if (have > 2) {
			out.resize(out.size() - (have - 2));
		}
		line_start = true;
	}

	void text(const char *data, size_t len) {
		if (data == nullptr || len == 0) {
			return;
		}
		if (pre) {
			for (size_t i = 0; i < len; ++i) {
				char c = data[i];
				if (c == '\r') {
					continue;
				}
				if (c == '\t') {
					out.append("    ");
					line_start = false;
				} else {
					out.push_back(c);
					line_start = c == '\n';
				}
			}
			return;
		}

		for (size_t i = 0; i < len; ++i) {
			unsigned char c = static_cast<unsigned char>(data[i]);
			if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
				space = true;
				continue;
			}
			flushSpace();
			out.push_back(static_cast<char>(c));
			line_start = false;
		}
	}

	void walk(lxb_dom_node_t *node) {
		if (node == nullptr) {
			return;
		}
		if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
			size_t len = 0;
			const lxb_char_t *content = lxb_dom_node_text_content(node, &len);
			text(reinterpret_cast<const char *>(content), len);
			return;
		}
		if (node->type != LXB_DOM_NODE_TYPE_ELEMENT) {
			return;
		}
		visit(node);
	}

	void recordAnchors(lxb_dom_node_t *node, const std::string &tag) {
		std::string id = attribute(node, "id");
		if (!id.empty()) {
			anchors.push_back({id, out.size()});
		}
		if (tag == "a") {
			std::string name = attribute(node, "name");
			if (!name.empty()) {
				anchors.push_back({name, out.size()});
			}
		}
	}

	void visit(lxb_dom_node_t *node) {
		size_t name_len = 0;
		const lxb_char_t *raw_name = lxb_dom_node_name(node, &name_len);
		if (raw_name == nullptr || name_len == 0) {
			return;
		}
		std::string tag = lower(std::string_view(reinterpret_cast<const char *>(raw_name), name_len));

		if (isHidden(node) ||
		    oneOf(tag, {"script", "style", "noscript", "template", "svg", "math", "iframe",
		                "object", "embed", "canvas", "audio", "video", "source", "track",
		                "map", "area", "head", "title", "meta", "link", "base"})) {
			return;
		}

		if (tag == "br") return gap(1);
		if (tag == "hr") return gap(2);
		if (tag == "wbr") return;

		if (tag == "img") {
			std::string alt = attribute(node, "alt");
			if (alt.empty()) {
				alt = attribute(node, "title");
			}
			if (!alt.empty()) {
				inlineRaw("[" + alt + "]");
			}
			return;
		}

		if (tag == "input") {
			std::string type = lower(attribute(node, "type"));
			std::string value = attribute(node, "value");
			if (!value.empty() && oneOf(type, {"submit", "button", "reset"})) {
				inlineRaw("[" + value + "]");
			}
			return;
		}

		bool heading = tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6';
		bool spaced = heading || oneOf(tag, {"p", "blockquote", "pre", "table", "ul", "ol", "dl", "figure"});
		bool block = spaced || oneOf(tag, {"address", "article", "aside", "caption", "center",
		                                  "details", "dialog", "div", "dt", "dd", "fieldset",
		                                  "figcaption", "footer", "form", "header", "hgroup",
		                                  "legend", "li", "main", "menu", "nav", "search",
		                                  "section", "summary", "tr", "tbody"});

		if (tag == "ul" || tag == "ol") {
			lists.push_back(tag == "ol" ? 0 : -1);
			gap(2);
		} else if (tag == "table") {
			table_cells.push_back(0);
			gap(2);
		} else if (tag == "li") {
			gap(1);
			if (!lists.empty() && lists.back() >= 0) {
				raw(std::to_string(++lists.back()) + ". ");
			} else {
				raw("\xE2\x80\xA2 ");
			}
		} else if (tag == "tr") {
			if (!table_cells.empty()) {
				table_cells.back() = 0;
			}
			gap(1);
		} else if ((tag == "td" || tag == "th") && !table_cells.empty()) {
			if (table_cells.back()++ > 0) {
				raw(" | ");
			}
		} else if (tag == "dt") {
			gap(1);
		} else if (tag == "dd") {
			gap(1);
			raw("  ");
		} else if (spaced) {
			gap(2);
		} else if (block) {
			gap(1);
		}

		recordAnchors(node, tag);

		bool opened_link = false;
		if (tag == "a") {
			std::string href = attribute(node, "href");
			if (!href.empty()) {
				flushSpace();
				size_t start = out.size();
				open_links.push_back(links.size());
				links.push_back(Link{start, start, href});
				opened_link = true;
			}
		}

		if (tag == "pre") {
			gap(2);
			pre = true;
		}

		for (lxb_dom_node_t *child = node->first_child; child != nullptr; child = child->next) {
			walk(child);
		}

		if (opened_link && !open_links.empty()) {
			size_t index = open_links.back();
			open_links.pop_back();
			size_t end = out.size();
			while (end > links[index].start &&
			       (out[end - 1] == ' ' || out[end - 1] == '\n' || out[end - 1] == '\t')) {
				--end;
			}
			links[index].end = end;
		}

		if (tag == "pre") {
			pre = false;
			gap(2);
		} else if (tag == "ul" || tag == "ol") {
			if (!lists.empty()) {
				lists.pop_back();
			}
			gap(2);
		} else if (tag == "table") {
			if (!table_cells.empty()) {
				table_cells.pop_back();
			}
			gap(2);
		} else if (oneOf(tag, {"li", "tr", "dt", "dd"})) {
			gap(1);
		} else if (spaced) {
			gap(2);
		} else if (block) {
			gap(1);
		}
	}
};

} // namespace

Document parse_document(const char *raw_bytes, size_t html_len) {
	Document doc;
	if (raw_bytes == nullptr) {
		doc.text = "\n";
		return doc;
	}

	lxb_html_parser_t *parser = lxb_html_parser_create();
	if (parser == nullptr || lxb_html_parser_init(parser) != LXB_STATUS_OK) {
		if (parser != nullptr) {
			lxb_html_parser_destroy(parser);
		}
		doc.text = "\n";
		return doc;
	}

	lxb_html_document_t *html = lxb_html_parse(
		parser,
		reinterpret_cast<const lxb_char_t *>(raw_bytes),
		html_len);

	if (html != nullptr) {
		lxb_dom_node_t *root = html->body
			? lxb_dom_interface_node(html->body)
			: lxb_dom_interface_node(html);
		Extractor extractor(doc);
		extractor.walkChildren(root);
		extractor.finish();
		lxb_html_document_destroy(html);
	} else {
		doc.text = "\n";
	}

	lxb_html_parser_destroy(parser);
	return doc;
}

std::string parser(const char *raw_bytes, size_t html_len) {
	return parse_document(raw_bytes, html_len).text;
}
