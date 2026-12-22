#include "entities.h"
#include <cstring>
#include <string>
#include <array>

constexpr std::array<const char*, 24> entities = {"&amp;", "&lt;", "&gt;", "&quot;", "&#39;", "&apos;", "&nbsp;", "&ndash;", "&mdash;", "&hellip;", "&laquo;", "&raquo;", "&lsquo;", "&rsquo;", "&ldquo;", "&rdquo;", "&copy;", "&reg;", "&trade;", "&bull;", "&middot;", "&deg;", "&plusmn;", "&rarr;"};
constexpr std::array<const char*, 24> entities_symbols = {"&", "<", ">", "\"", "'", "'", " ", "–", "—", "…", "«", "»", "‘", "’", "“", "”", "©", "®", "™", "•", "·", "°", "±", "→"};

std::string do_entities(std::string out) {
	for (size_t i = 0; i < entities.size(); ++i) {
		size_t pos = 0;
		while ((pos = out.find(entities[i], pos)) != std::string::npos) {
			out.replace(pos, entities[i].length(), entities_symbols[i]);
			pos += entities_symbols[i].length();
		}
	}
	return out;
}