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

static std::string encodeNewlines(const std::string &s) {
	std::string result;
	for (char c : s) {
		if (c == '\n') {
			result += "\\n";
		} else {
			result += c;
		}
	}
	return result;
}

static std::string decodeNewlines(const std::string &s) {
	std::string result;
	for (size_t i = 0; i < s.size();) {
		if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'n') {
			result += '\n';
			i += 2;
		} else {
			result += s[i];
			++i;
		}
	}
	return result;
}

static bool parseBool(const std::string &value, bool &result) {
	std::string lowered = value;
	for (char &c : lowered) {
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	if (lowered == "0" || lowered == "false" || lowered == "off" || lowered == "no") {
		result = false;
		return true;
	}
	if (lowered == "1" || lowered == "true" || lowered == "on" || lowered == "yes") {
		result = true;
		return true;
	}
	return false;
}

static bool parseBoundedInt(const std::string &value, int minimum, int maximum,
                            int &result) {
	try {
		size_t used = 0;
		int parsed = std::stoi(value, &used);
		if (used == value.size() && parsed >= minimum && parsed <= maximum) {
			result = parsed;
			return true;
		}
	} catch (...) {
		// Некорректное значение оставляем по умолчанию.
	}
	return false;
}

bool valid_theme(const std::string &theme) {
	return theme == "default" || theme == "mono" || theme == "green" ||
	       theme == "amber" || theme == "ocean" || theme == "nord" ||
	       theme == "gruvbox" || theme == "solarized" || theme == "dracula" ||
	       theme == "rose-pine" || theme == "tokyo" || theme == "catppuccin" ||
	       theme == "matrix";
}

bool valid_color(const std::string &color) {
	if (color.empty()) {
		return true;
	}
	return color == "black" || color == "red" || color == "green" ||
	       color == "yellow" || color == "blue" || color == "magenta" ||
	       color == "cyan" || color == "white" || color == "bright_black" ||
	       color == "bright_red" || color == "bright_green" ||
	       color == "bright_yellow" || color == "bright_blue" ||
	       color == "bright_magenta" || color == "bright_cyan" ||
	       color == "bright_white";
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
		defaults += "# User-Agent header sent with HTTP requests\n";
		defaults += "user_agent=BareBrowser/0.3 (contact@example.com)\n";
		defaults += "# HTTP version: auto, 0.9, 1.0, 1.1, 2, 3 (HTTP/3 uses UDP/QUIC)\n";
		defaults += "http_version=auto\n";
		defaults += "# connect and transfer timeouts in seconds\n";
		defaults += "connect_timeout=10\n";
		defaults += "transfer_timeout=30\n";
		defaults += "# maximum response body size in MiB\n";
		defaults += "max_response_mb=32\n";
		defaults += "# maximum redirects to follow (0 = do not follow redirects)\n";
		defaults += "max_redirects=5\n";
		defaults += "# allow connections to private/loopback/link-local addresses (0 = blocked)\n";
		defaults += "allow_private_addresses=0\n";
		defaults += "# enable Tor and route HTTP(S)/.onion/tor:// URLs through its SOCKS proxy\n";
		defaults += "tor_enabled=0\n";
		defaults += "# Tor SOCKS proxy host and port\n";
		defaults += "tor_proxy_host=127.0.0.1\n";
		defaults += "tor_proxy_port=9050\n";
		defaults += "# Tor obfs4 bridges: off, auto, or manual\n";
		defaults += "tor_bridge_mode=auto\n";
		defaults += "# custom obfs4 bridges (one per line)\n";
		defaults += "tor_manual_bridges=\n";
		defaults += "# protocol families for non-HTTP(S) browsing (0 = disabled)\n";
		defaults += "enable_ftp=1\n";
		defaults += "enable_sftp=1\n";
		defaults += "enable_gopher=1\n";
		defaults += "enable_gemini=1\n";
		defaults += "enable_spartan=1\n";
		defaults += "enable_finger=1\n";
		defaults += "enable_file=1\n";
		defaults += "enable_smb=1\n";
		defaults += "# show directory listings (FTP/file/SMB) and dotfiles in local listings\n";
		defaults += "directory_listing=1\n";
		defaults += "show_hidden_files=1\n";
		defaults += "# maximum number of saved history entries\n";
		defaults += "history_limit=500\n";
		defaults += "# record visited pages in history (0 = disabled, incognito-like)\n";
		defaults += "save_history=1\n";
		defaults += "# visual theme: default, mono, green, amber, ocean, nord, gruvbox, solarized, dracula, rose-pine, tokyo, catppuccin, matrix\n";
		defaults += "theme=default\n";
		defaults += "# color overrides (empty = theme): black/red/green/yellow/blue/magenta/cyan/white or bright_*\n";
		defaults += "link_color=\n";
		defaults += "fragment_color=\n";
		defaults += "control_color=\n";
		defaults += "accent_color=\n";
		defaults += "selection_fg=\n";
		defaults += "selection_bg=\n";
		defaults += "status_fg=\n";
		defaults += "status_bg=\n";
		defaults += "# show ASCII logo on start screen, underline links, and show navigation hints\n";
		defaults += "show_logo=1\n";
		defaults += "underline_links=1\n";
		defaults += "status_hints=1\n";
		defaults += "# tab width in spaces and maximum page width (0 = full terminal)\n";
		defaults += "tab_width=4\n";
		defaults += "page_width=0\n";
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
		} else if (key == "user_agent") {
			if (!value.empty()) {
				user_agent = value;
			}
		} else if (key == "history_limit") {
			parseBoundedInt(value, 1, 1000000, history_limit);
		} else if (key == "save_history") {
			parseBool(value, save_history);
		} else if (key == "http_version") {
			if (value == "auto" || value == "0.9" || value == "1.0" ||
			    value == "1.1" || value == "2" || value == "3") {
				http_version = value;
			}
		} else if (key == "connect_timeout") {
			parseBoundedInt(value, 1, 3600, connect_timeout);
		} else if (key == "transfer_timeout") {
			parseBoundedInt(value, 1, 86400, transfer_timeout);
		} else if (key == "max_response_mb") {
			parseBoundedInt(value, 1, 4096, max_response_mb);
		} else if (key == "max_redirects") {
			parseBoundedInt(value, 0, 100, max_redirects);
		} else if (key == "allow_private_addresses") {
			parseBool(value, allow_private_addresses);
		} else if (key == "tor_enabled") {
			parseBool(value, tor_enabled);
		} else if (key == "tor_proxy_host") {
			bool valid = !value.empty() && value != "0.0.0.0" &&
				value != "::" && value != "[::]";
			for (unsigned char c : value) {
				if (std::isspace(c) || c < 0x20 || c == 0x7f) {
					valid = false;
					break;
				}
			}
			if (valid) {
				tor_proxy_host = value;
			}
		} else if (key == "tor_proxy_port") {
			parseBoundedInt(value, 1, 65535, tor_proxy_port);
		} else if (key == "tor_bridge_mode") {
			if (value == "off" || value == "auto" || value == "manual") {
				tor_bridge_mode = value;
			}
		} else if (key == "tor_manual_bridges") {
			tor_manual_bridges = decodeNewlines(value);
		} else if (key == "enable_ftp") {
			parseBool(value, protocols.ftp);
		} else if (key == "enable_sftp") {
			parseBool(value, protocols.sftp);
		} else if (key == "enable_gopher") {
			parseBool(value, protocols.gopher);
		} else if (key == "enable_gemini") {
			parseBool(value, protocols.gemini);
		} else if (key == "enable_spartan") {
			parseBool(value, protocols.spartan);
		} else if (key == "enable_finger") {
			parseBool(value, protocols.finger);
		} else if (key == "enable_file") {
			parseBool(value, protocols.file);
		} else if (key == "enable_smb") {
			parseBool(value, protocols.smb);
		} else if (key == "directory_listing") {
			parseBool(value, protocols.directory_listing);
		} else if (key == "show_hidden_files") {
			parseBool(value, protocols.show_hidden_files);
		} else if (key == "theme") {
			if (valid_theme(value)) {
				theme = value;
			}
		} else if (key == "link_color") {
			if (valid_color(value)) {
				link_color = value;
			}
		} else if (key == "fragment_color") {
			if (valid_color(value)) {
				fragment_color = value;
			}
		} else if (key == "control_color") {
			if (valid_color(value)) {
				control_color = value;
			}
		} else if (key == "accent_color") {
			if (valid_color(value)) {
				accent_color = value;
			}
		} else if (key == "selection_fg") {
			if (valid_color(value)) {
				selection_fg = value;
			}
		} else if (key == "selection_bg") {
			if (valid_color(value)) {
				selection_bg = value;
			}
		} else if (key == "status_fg") {
			if (valid_color(value)) {
				status_fg = value;
			}
		} else if (key == "status_bg") {
			if (valid_color(value)) {
				status_bg = value;
			}
		} else if (key == "show_logo") {
			parseBool(value, show_logo);
		} else if (key == "underline_links") {
			parseBool(value, underline_links);
		} else if (key == "status_hints") {
			parseBool(value, status_hints);
		} else if (key == "tab_width") {
			parseBoundedInt(value, 1, 16, tab_width);
		} else if (key == "page_width") {
			parseBoundedInt(value, 0, 1000, page_width);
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
	content += "# User-Agent header sent with HTTP requests\n";
	content += "user_agent=" + user_agent + "\n";
	content += "# HTTP version: auto, 0.9, 1.0, 1.1, 2, 3 (HTTP/3 uses UDP/QUIC)\n";
	content += "http_version=" + http_version + "\n";
	content += "# connect and transfer timeouts in seconds\n";
	content += "connect_timeout=" + std::to_string(connect_timeout) + "\n";
	content += "transfer_timeout=" + std::to_string(transfer_timeout) + "\n";
	content += "# maximum response body size in MiB\n";
	content += "max_response_mb=" + std::to_string(max_response_mb) + "\n";
	content += "# maximum redirects to follow (0 = do not follow redirects)\n";
	content += "max_redirects=" + std::to_string(max_redirects) + "\n";
	content += "# allow connections to private/loopback/link-local addresses (0 = blocked)\n";
	content += "allow_private_addresses=" +
		std::string(allow_private_addresses ? "1" : "0") + "\n";
	content += "tor_enabled=" + std::string(tor_enabled ? "1" : "0") + "\n";
	content += "tor_proxy_host=" + tor_proxy_host + "\n";
	content += "tor_proxy_port=" + std::to_string(tor_proxy_port) + "\n";
	content += "tor_bridge_mode=" + tor_bridge_mode + "\n";
	content += "tor_manual_bridges=" + encodeNewlines(tor_manual_bridges) + "\n";
	content += "# protocol families for non-HTTP(S) browsing (0 = disabled)\n";
	content += "enable_ftp=" + std::string(protocols.ftp ? "1" : "0") + "\n";
	content += "enable_sftp=" + std::string(protocols.sftp ? "1" : "0") + "\n";
	content += "enable_gopher=" + std::string(protocols.gopher ? "1" : "0") + "\n";
	content += "enable_gemini=" + std::string(protocols.gemini ? "1" : "0") + "\n";
	content += "enable_spartan=" + std::string(protocols.spartan ? "1" : "0") + "\n";
	content += "enable_finger=" + std::string(protocols.finger ? "1" : "0") + "\n";
	content += "enable_file=" + std::string(protocols.file ? "1" : "0") + "\n";
	content += "enable_smb=" + std::string(protocols.smb ? "1" : "0") + "\n";
	content += "# show directory listings (FTP/file/SMB) and dotfiles in local listings\n";
	content += "directory_listing=" +
		std::string(protocols.directory_listing ? "1" : "0") + "\n";
	content += "show_hidden_files=" +
		std::string(protocols.show_hidden_files ? "1" : "0") + "\n";
	content += "# maximum number of saved history entries\n";
	content += "history_limit=" + std::to_string(history_limit) + "\n";
	content += "# record visited pages in history (0 = disabled, incognito-like)\n";
	content += "save_history=" + std::string(save_history ? "1" : "0") + "\n";
	content += "# visual theme: default, mono, green, amber, ocean, nord, gruvbox, solarized, dracula, rose-pine, tokyo, catppuccin, matrix\n";
	content += "theme=" + theme + "\n";
	content += "# color overrides (empty = theme): black/red/green/yellow/blue/magenta/cyan/white or bright_*\n";
	content += "link_color=" + link_color + "\n";
	content += "fragment_color=" + fragment_color + "\n";
	content += "control_color=" + control_color + "\n";
	content += "accent_color=" + accent_color + "\n";
	content += "selection_fg=" + selection_fg + "\n";
	content += "selection_bg=" + selection_bg + "\n";
	content += "status_fg=" + status_fg + "\n";
	content += "status_bg=" + status_bg + "\n";
	content += "# show ASCII logo on start screen, underline links, and show navigation hints\n";
	content += "show_logo=" + std::string(show_logo ? "1" : "0") + "\n";
	content += "underline_links=" + std::string(underline_links ? "1" : "0") + "\n";
	content += "status_hints=" + std::string(status_hints ? "1" : "0") + "\n";
	content += "# tab width in spaces and maximum page width (0 = full terminal)\n";
	content += "tab_width=" + std::to_string(tab_width) + "\n";
	content += "page_width=" + std::to_string(page_width) + "\n";
	return write_file_atomic(path, content);
}
