#include "charset.h"
#include <uchardet/uchardet.h>
#include <unicode/ucnv.h>
#include <unicode/utypes.h>
#include <vector>

namespace {

bool isSpaceChar(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string trim(const std::string &s) {
	size_t start = 0;
	while (start < s.size() && isSpaceChar(s[start])) {
		++start;
	}
	size_t end = s.size();
	while (end > start && isSpaceChar(s[end - 1])) {
		--end;
	}
	return s.substr(start, end - start);
}

std::string extractCharsetValue(const std::string &s, size_t pos) {
	while (pos < s.size() && isSpaceChar(s[pos])) {
		++pos;
	}
	if (pos >= s.size()) {
		return std::string();
	}
	if (s[pos] == '"' || s[pos] == '\'') {
		char quote = s[pos];
		++pos;
		std::string value;
		while (pos < s.size() && s[pos] != quote) {
			value += s[pos];
			++pos;
		}
		return trim(value);
	}
	std::string value;
	while (pos < s.size() && !isSpaceChar(s[pos]) && s[pos] != ';' && s[pos] != '>') {
		value += s[pos];
		++pos;
	}
	return trim(value);
}

bool charsetFromContentType(const std::string &content_type, std::string &out) {
	size_t pos = content_type.find("charset=");
	if (pos == std::string::npos) {
		return false;
	}
	out = extractCharsetValue(content_type, pos + 8);
	return !out.empty();
}

bool isUtf8(const std::string &s) {
	size_t i = 0;
	size_t n = s.size();
	while (i < n) {
		unsigned char first = static_cast<unsigned char>(s[i]);
		if (first < 0x80) {
			++i;
			continue;
		}
		int extra = 0;
		uint32_t code = 0;
		if ((first & 0xE0) == 0xC0) {
			extra = 1;
			code = first & 0x1F;
			if (code < 0x2) {
				return false;
			}
		} else if ((first & 0xF0) == 0xE0) {
			extra = 2;
			code = first & 0x0F;
			if (code < 0x1) {
				return false;
			}
		} else if ((first & 0xF8) == 0xF0) {
			extra = 3;
			code = first & 0x07;
			if (code < 0x1) {
				return false;
			}
		} else {
			return false;
		}
		if (i + static_cast<size_t>(extra) >= n) {
			return false;
		}
		for (int j = 1; j <= extra; ++j) {
			unsigned char next = static_cast<unsigned char>(s[i + j]);
			if ((next & 0xC0) != 0x80) {
				return false;
			}
			code = (code << 6) | (next & 0x3F);
		}
		if ((extra == 1 && code < 0x80) ||
		    (extra == 2 && code < 0x800) ||
		    (extra == 3 && code < 0x10000)) {
			return false;
		}
		if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
			return false;
		}
		i += static_cast<size_t>(extra) + 1;
	}
	return true;
}

std::string bomCharset(const std::string &b) {
	if (b.size() >= 3 &&
	    static_cast<unsigned char>(b[0]) == 0xEF &&
	    static_cast<unsigned char>(b[1]) == 0xBB &&
	    static_cast<unsigned char>(b[2]) == 0xBF) {
		return "UTF-8";
	}
	if (b.size() >= 2 &&
	    static_cast<unsigned char>(b[0]) == 0xFF &&
	    static_cast<unsigned char>(b[1]) == 0xFE) {
		if (b.size() >= 4 &&
		    static_cast<unsigned char>(b[2]) == 0x00 &&
		    static_cast<unsigned char>(b[3]) == 0x00) {
			return "UTF-32LE";
		}
		return "UTF-16LE";
	}
	if (b.size() >= 2 &&
	    static_cast<unsigned char>(b[0]) == 0xFE &&
	    static_cast<unsigned char>(b[1]) == 0xFF) {
		if (b.size() >= 4 &&
		    static_cast<unsigned char>(b[2]) == 0x00 &&
		    static_cast<unsigned char>(b[3]) == 0x00) {
			return "UTF-32BE";
		}
		return "UTF-16BE";
	}
	return std::string();
}

std::string metaCharset(const std::string &b) {
	size_t limit = b.size() < 2048 ? b.size() : 2048;
	std::string head = b.substr(0, limit);
	size_t pos = head.find("charset=");
	if (pos != std::string::npos) {
		std::string value = extractCharsetValue(head, pos + 8);
		if (!value.empty()) {
			return value;
		}
	}
	pos = head.find("encoding=");
	if (pos != std::string::npos) {
		std::string value = extractCharsetValue(head, pos + 9);
		if (!value.empty()) {
			return value;
		}
	}
	return std::string();
}

std::string detectCharsetViaUchardet(const std::string &b) {
	uchardet_t ud = uchardet_new();
	if (ud == nullptr) {
		return std::string();
	}
	uchardet_handle_data(ud, b.data(), b.size());
	uchardet_data_end(ud);
	const char *name = uchardet_get_charset(ud);
	uchardet_delete(ud);
	if (name == nullptr || *name == '\0') {
		return std::string();
	}
	return name;
}

std::string detectCharset(const std::string &b, const std::string &content_type) {
	std::string charset;
	if (charsetFromContentType(content_type, charset) && !charset.empty()) {
		return charset;
	}
	std::string bom = bomCharset(b);
	if (!bom.empty()) {
		return bom;
	}
	std::string meta = metaCharset(b);
	if (!meta.empty()) {
		return meta;
	}
	if (isUtf8(b)) {
		return "UTF-8";
	}
	std::string detected = detectCharsetViaUchardet(b);
	if (!detected.empty()) {
		return detected;
	}
	return std::string();
}

std::string stripUtfBom(const std::string &b, const std::string &charset) {
	if (charset == "UTF-16LE" && b.size() >= 2 &&
	    static_cast<unsigned char>(b[0]) == 0xFF &&
	    static_cast<unsigned char>(b[1]) == 0xFE) {
		return b.substr(2);
	}
	if (charset == "UTF-16BE" && b.size() >= 2 &&
	    static_cast<unsigned char>(b[0]) == 0xFE &&
	    static_cast<unsigned char>(b[1]) == 0xFF) {
		return b.substr(2);
	}
	if (charset == "UTF-32LE" && b.size() >= 4 &&
	    static_cast<unsigned char>(b[0]) == 0xFF &&
	    static_cast<unsigned char>(b[1]) == 0xFE &&
	    static_cast<unsigned char>(b[2]) == 0x00 &&
	    static_cast<unsigned char>(b[3]) == 0x00) {
		return b.substr(4);
	}
	if (charset == "UTF-32BE" && b.size() >= 4 &&
	    static_cast<unsigned char>(b[0]) == 0x00 &&
	    static_cast<unsigned char>(b[1]) == 0x00 &&
	    static_cast<unsigned char>(b[2]) == 0xFE &&
	    static_cast<unsigned char>(b[3]) == 0xFF) {
		return b.substr(4);
	}
	return b;
}

std::string convertToUtf8(const std::string &b, const std::string &charset) {
	if (charset == "UTF-8" || charset == "US-ASCII" || charset == "ASCII") {
		return b;
	}
	UErrorCode err = U_ZERO_ERROR;
	int32_t capacity = static_cast<int32_t>(b.size() * 4) + 1;
	std::vector<char> target(capacity);
	int32_t length = ucnv_convert("UTF-8", charset.c_str(), target.data(), capacity,
	                               b.data(), static_cast<int32_t>(b.size()), &err);
	if (U_FAILURE(err) || length < 0) {
		return std::string();
	}
	return std::string(target.data(), length > 0 ? length : 0);
}

} // namespace

std::string decode_response_body(const std::string &body,
                                 const std::string &content_type) {
	std::string charset = detectCharset(body, content_type);
	if (charset.empty()) {
		return body;
	}
	if (charset == "UTF-8" || charset == "US-ASCII" || charset == "ASCII") {
		return body;
	}
	std::string payload = body;
	if (charset == "UTF-16LE" || charset == "UTF-16BE" ||
	    charset == "UTF-32LE" || charset == "UTF-32BE") {
		payload = stripUtfBom(payload, charset);
	}
	std::string converted = convertToUtf8(payload, charset);
	if (converted.empty()) {
		return body;
	}
	return converted;
}
