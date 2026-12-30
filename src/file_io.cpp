#include "file_io.h"
#include "resource.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

bool write_file_atomic(const std::string &path, const std::string &content,
                       std::string *error) {
	auto fail = [&](const std::string &message) {
		if (error != nullptr) {
			*error = message;
		}
		return false;
	};

	std::error_code fs_error;
	std::filesystem::path target(path);
	if (target.has_parent_path()) {
		std::filesystem::create_directories(target.parent_path(), fs_error);
		if (fs_error) {
			return fail(fs_error.message());
		}
	}

	std::string temporary_template = path + ".tmp.XXXXXX";
	std::vector<char> buffer(temporary_template.begin(), temporary_template.end());
	buffer.push_back('\0');
	int fd = ::mkstemp(buffer.data());
	if (fd < 0) {
		return fail(std::strerror(errno));
	}
	std::string temporary(buffer.data());
	TempPathGuard temp_guard(temporary);
	FdGuard fd_guard(fd);

	size_t offset = 0;
	while (offset < content.size()) {
		size_t remaining = content.size() - offset;
		size_t chunk = std::min(remaining,
		                        static_cast<size_t>(std::numeric_limits<ssize_t>::max()));
		ssize_t written = ::write(fd_guard.get(), content.data() + offset, chunk);
		if (written < 0) {
			if (errno == EINTR) {
				continue;
			}
			std::string message = std::strerror(errno);
			return fail(message);
		}
		if (written == 0) {
			return fail("short write");
		}
		offset += static_cast<size_t>(written);
	}

	int close_status = fd_guard.close();
	if (close_status != 0) {
		std::string message = std::strerror(errno);
		return fail(message);
	}
	if (std::rename(temp_guard.path().c_str(), path.c_str()) != 0) {
		std::string message = std::strerror(errno);
		return fail(message);
	}
	temp_guard.release();
	return true;
}
