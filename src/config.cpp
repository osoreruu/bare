#include "config.h"
#include "file_io.h"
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
		std::string defaults;
		defaults += "# Bare browser configuration\n";
		defaults += "# homepage is pre-filled on the start screen\n";
		defaults += "homepage=\n";
		defaults += "# default directory for downloads (empty = current directory)\n";
		defaults += "download_dir=\n";
		defaults += "# maximum number of saved history entries\n";
		defaults += "history_limit=500\n";
		defaults += "# record visited pages in history (0 = disabled, incognito-like)\n";
		defaults += "save_history=1\n";
		defaults += "# HTTP version: auto, 0.9, 1.0, 1.1, 2, 3 (HTTP/3 uses UDP/QUIC)\n";
		defaults += "http_version=auto\n";
		write_file_atomic(path, defaults);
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
				size_t used = 0;
				int limit = std::stoi(value, &used);
				if (used == value.size() && limit > 0) {
					history_limit = limit;
				}
			} catch (...) {
				// Некорректное значение оставляем по умолчанию.
			}
		} else if (key == "save_history") {
			std::string lowered = value;
			for (char &c : lowered) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			if (lowered == "0" || lowered == "false" || lowered == "off" || lowered == "no") {
				save_history = false;
			} else if (lowered == "1" || lowered == "true" || lowered == "on" || lowered == "yes") {
				save_history = true;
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
	std::string content;
	content += "# Bare browser configuration\n";
	content += "# homepage is pre-filled on the start screen\n";
	content += "homepage=" + homepage + "\n";
	content += "# default directory for downloads (empty = current directory)\n";
	content += "download_dir=" + download_dir + "\n";
	content += "# maximum number of saved history entries\n";
	content += "history_limit=" + std::to_string(history_limit) + "\n";
	content += "# record visited pages in history (0 = disabled, incognito-like)\n";
	content += "save_history=" + std::string(save_history ? "1" : "0") + "\n";
	content += "# HTTP version: auto, 0.9, 1.0, 1.1, 2, 3 (HTTP/3 uses UDP/QUIC)\n";
	content += "http_version=" + http_version + "\n";
	return write_file_atomic(path, content);
}
