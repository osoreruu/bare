#include "config.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

static std::string configDirectory() {
	const char *xdg = std::getenv("XDG_CONFIG_HOME");
	if (xdg != nullptr && *xdg != '\0') {
		return std::string(xdg) + "/bare";
	}
	const char *home = std::getenv("HOME");
	if (home != nullptr && *home != '\0') {
		return std::string(home) + "/.config/bare";
	}
	return ".bare";
}

static std::string trim(const std::string &value) {
	size_t start = 0;
	while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
		++start;
	}
	size_t end = value.size();
	while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
		--end;
	}
	return value.substr(start, end - start);
}

Config::Config() {
	std::string directory = configDirectory();
	path = directory + "/config";

	std::error_code error;
	std::filesystem::create_directories(directory, error);

	if (!std::filesystem::exists(path, error)) {
		std::ofstream output(path);
		output << "# Bare browser configuration\n"
		       << "# homepage is pre-filled on the start screen\n"
		       << "homepage=\n"
		       << "# default directory for downloads (empty = current directory)\n"
		       << "download_dir=\n"
		       << "# maximum number of saved history entries\n"
		       << "history_limit=500\n";
		output.close();
	}

	std::ifstream input(path);
	std::string line;
	while (std::getline(input, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		std::string cleaned = trim(line);
		if (cleaned.empty() || cleaned[0] == '#') {
			continue;
		}
		size_t separator = cleaned.find('=');
		if (separator == std::string::npos) {
			continue;
		}
		std::string key = trim(cleaned.substr(0, separator));
		std::string value = trim(cleaned.substr(separator + 1));

		if (key == "homepage") {
			homepage = value;
		} else if (key == "download_dir") {
			download_dir = value;
		} else if (key == "history_limit") {
			try {
				int limit = std::stoi(value);
				if (limit > 0) {
					history_limit = limit;
				}
			} catch (...) {
				// Некорректное значение оставляем по умолчанию.
			}
		} else if (key == "http_version") {
			if (value == "auto" || value == "0.9" || value == "1.0" ||
			    value == "1.1" || value == "2" || value == "3") {
				http_version = value;
			}
		}
	}
}

bool Config::save() const {
	std::error_code error;
	std::filesystem::path file(path);
	if (file.has_parent_path()) {
		std::filesystem::create_directories(file.parent_path(), error);
		if (error) {
			return false;
		}
	}

	std::string temporary = path + ".tmp";
	std::ofstream output(temporary, std::ios::trunc);
	if (!output) {
		return false;
	}
	output << "# Bare browser configuration\n"
	       << "# homepage is pre-filled on the start screen\n"
	       << "homepage=" << homepage << '\n'
	       << "# default directory for downloads (empty = current directory)\n"
	       << "download_dir=" << download_dir << '\n'
	       << "# maximum number of saved history entries\n"
	       << "history_limit=" << history_limit << '\n'
	       << "# HTTP version: auto, 0.9, 1.0, 1.1, 2, 3 (HTTP/3 uses UDP/QUIC)\n"
	       << "http_version=" << http_version << '\n';
	output.close();
	if (!output) {
		std::error_code ignored;
		std::filesystem::remove(temporary, ignored);
		return false;
	}

	std::filesystem::rename(temporary, path, error);
	if (error) {
		std::error_code ignored;
		std::filesystem::remove(temporary, ignored);
		return false;
	}
	return true;
}
