#pragma once
#include <string>

// Atomically replaces `path` with `content`. Creates missing parent
// directories. On failure the existing file is left untouched.
bool write_file_atomic(const std::string &path, const std::string &content,
                       std::string *error = nullptr);
