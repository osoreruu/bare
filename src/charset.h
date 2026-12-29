#pragma once
#include <string>

// Detects the charset of a response body and converts non-UTF-8 bodies to
// UTF-8. Detection order: Content-Type charset, BOM, HTML/XML meta charset,
// UTF-8 validation, then uchardet. Returns the original body when no
// conversion is possible or the body contains NUL bytes.
std::string decode_response_body(const std::string &body,
                                 const std::string &content_type);
