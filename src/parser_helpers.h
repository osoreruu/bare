#pragma once
#include <lexbor/dom/interfaces/node.h>
#include <initializer_list>
#include <string>
#include <string_view>

namespace parser_detail {

bool oneOf(std::string_view tag, std::initializer_list<std::string_view> set);
std::string lower(std::string_view value);
std::string attribute(lxb_dom_node_t *node, const char *name);
bool hasAttribute(lxb_dom_node_t *node, const char *name);
bool isHidden(lxb_dom_node_t *node);
std::string trim(std::string value);
std::string cleanText(const std::string &value);
std::string nodeName(lxb_dom_node_t *node);
std::string nodeText(lxb_dom_node_t *node);
std::string stripControlChars(std::string_view value);
int displayWidth(const std::string &value);
int parseSize(const std::string &value, int fallback);

} // namespace parser_detail
