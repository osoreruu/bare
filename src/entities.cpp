#include "entities.h"
#include <lexbor/html/parser.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <string>

static void collect_text(lxb_dom_node_t *node, std::string &out) {
	if (!node) {
		return;
	}
	if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
		size_t len = 0;
		const lxb_char_t *text = lxb_dom_node_text_content(node, &len);
		if (text != nullptr) {
			out.append(reinterpret_cast<const char *>(text), len);
		}
		return;
	}
	for (lxb_dom_node_t *child = node->first_child; child != nullptr; child = child->next) {
		collect_text(child, out);
	}
}

std::string do_entities(std::string out) {
	if (out.find('&') == std::string::npos) {
		return out;
	}

	// Lexbor уже содержит полную таблицу HTML5-сущностей.
	// Экранируем только '<', чтобы текст не был разобран как разметка.
	std::string html;
	html.reserve(out.size() + 7);
	html += "<p>";
	for (char c : out) {
		if (c == '<') {
			html += "&lt;";
		} else {
			html.push_back(c);
		}
	}
	html += "</p>";

	lxb_html_parser_t *parser = lxb_html_parser_create();
	if (parser == nullptr || lxb_html_parser_init(parser) != LXB_STATUS_OK) {
		if (parser != nullptr) {
			lxb_html_parser_destroy(parser);
		}
		return out;
	}

	lxb_html_document_t *doc = lxb_html_parse(
		parser,
		reinterpret_cast<const lxb_char_t *>(html.data()),
		html.size());

	if (doc == nullptr) {
		lxb_html_parser_destroy(parser);
		return out;
	}

	std::string result;
	lxb_dom_node_t *root = doc->body
		? lxb_dom_interface_node(doc->body)
		: lxb_dom_interface_node(doc);
	collect_text(root, result);

	lxb_html_document_destroy(doc);
	lxb_html_parser_destroy(parser);
	return result;
}
