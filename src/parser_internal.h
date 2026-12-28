#pragma once
#include "parser_helpers.h"
#include "parser.h"
#include <lexbor/dom/interfaces/node.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace parser_detail {

class Extractor {
public:
	explicit Extractor(Document &document);
	void collectForms(lxb_dom_node_t *node, int depth);
	void walkChildren(lxb_dom_node_t *node);
	void finish();

private:
	Document &doc;

	std::string &out = doc.text;
	std::vector<Link> &links = doc.links;
	std::vector<Anchor> &anchors = doc.anchors;
	std::vector<Form> &forms = doc.forms;
	std::vector<FormControl> &controls = doc.controls;

	bool line_start = true;
	bool space = false;
	bool pre = false;
	std::vector<int> lists; // -1 = ul, >= 0 = счётчик ol
	std::vector<int> table_cells;
	std::vector<size_t> open_links;
	std::vector<int> form_stack;
	std::unordered_map<lxb_dom_node_t *, int> form_nodes;
	std::unordered_map<std::string, int> form_ids;

	void trimTrailingSpaces();
	void flushSpace();
	void raw(std::string_view text);
	void inlineRaw(std::string_view text);
	void gap(int wanted);
	void text(const char *data, size_t len);
	void walk(lxb_dom_node_t *node, int depth);

	static constexpr int max_depth = 256;

	int currentForm() const;
	int controlForm(lxb_dom_node_t *node) const;
	void addControl(FormControl control, const std::string &placeholder);
	void collectOptions(lxb_dom_node_t *node, FormControl &control, bool &found_selected, int depth);
	void handleInput(lxb_dom_node_t *node);
	void handleTextarea(lxb_dom_node_t *node);
	void handleSelect(lxb_dom_node_t *node);
	std::string descendantAlt(lxb_dom_node_t *node, int depth) const;
	void handleButton(lxb_dom_node_t *node);
	void recordAnchors(lxb_dom_node_t *node, const std::string &tag);
	void visit(lxb_dom_node_t *node, int depth);
};

} // namespace parser_detail
