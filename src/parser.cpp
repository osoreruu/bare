#include "parser.h"
#include <lexbor/html/parser.h>
#include <lexbor/dom/interfaces/element.h>
#include <string>
#include <cstring>
#include <cstddef>
#include <array>

static void DOMcleaner(lxb_dom_node_t *node, std::string &out) {
  if (!node) {
	return;
	}

  static constexpr std::array<const char *, 5> trash_tags = {
	  "SCRIPT", "STYLE", "NOSCRIPT", "SVG", "IFRAME"};

  for (lxb_dom_node_t *curr = node->first_child; curr != nullptr;) {
	lxb_dom_node_t *next = curr->next;

	if (curr->type == LXB_DOM_NODE_TYPE_TEXT) {
	  size_t len = 0;
	  const lxb_char_t *txt = lxb_dom_node_text_content(curr, &len);
	  if (txt != nullptr && len > 0) {
		out.append(reinterpret_cast<const char *>(txt), len);
		}
	  curr = next;
	  continue;
	}

	if (curr->type != LXB_DOM_NODE_TYPE_ELEMENT) {
	  curr = next;
	  continue;
	}

	size_t len = 0;
	const lxb_char_t *name = lxb_dom_node_name(curr, &len);
	bool removed = false;

	for (size_t i = 0; i < trash_tags.size() && name != nullptr; ++i) {
	  const char *tag = trash_tags[i];

	  if (std::strlen(tag) == len && std::memcmp(name, tag, len) == 0) {
		lxb_dom_node_remove(curr);
		lxb_dom_node_destroy(curr);
		removed = true;
		break;
		}
	}

	if (!removed) {
	  DOMcleaner(curr, out);
	}

	curr = next;
	}
}

std::string parser(const char *raw_bytes, size_t html_len) {
	lxb_html_parser_t *parser = lxb_html_parser_create();
	lxb_html_document_t *html;
	lxb_html_parser_init(parser);
	html = lxb_html_parse(parser, reinterpret_cast<const lxb_char_t *>(raw_bytes), html_len);
	std::string out;
	if (html != nullptr && html->body != nullptr) {
		DOMcleaner(lxb_dom_interface_node(html->body), out);
		out.push_back('\n');
	}
	lxb_html_document_destroy(html);
	lxb_html_parser_destroy(parser);
	return out;
}