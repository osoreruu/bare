#pragma once
#include <string>
#include <sys/types.h>

struct Config;

struct TorStatus {
	bool ok = false;
	bool started = false;
	bool reused = false;
	std::string error;
	std::string torrc_path;
	std::string log_path;
};

// Returns an install command for the current Linux distribution, e.g.
// "sudo pacman -S tor obfs4proxy".
std::string tor_install_hint();
std::string tor_install_hint_from_os_release(const std::string &content);

// Validates and normalizes user-supplied obfs4 bridge lines. Every line must
// start with "Bridge obfs4 " (the "Bridge " prefix is added when omitted).
// Returns normalized lines separated by '\n'; on failure sets `error`.
std::string normalize_bridge_lines(const std::string &raw, std::string &error);

// Extracts normalized obfs4 bridge lines from a Tor Project Moat JSON response
// (either raw bridge strings or bridge objects with type/address/port/etc.).
std::string parse_moat_bridges(const std::string &response, std::string &error);

// Builds a standalone torrc for the local Tor process. Returns an empty string
// and sets `error` when the configuration or paths are invalid.
std::string generate_torrc(const Config &config, const std::string &bridge_lines,
                           const std::string &obfs4proxy_path,
                           const std::string &data_dir, const std::string &log_path,
                           std::string &error);

class TorManager {
public:
	TorManager();
	~TorManager();

	TorManager(const TorManager &) = delete;
	TorManager &operator=(const TorManager &) = delete;

	// Reuses an already listening SOCKS proxy or starts a local tor process
	// with a generated torrc (including obfs4 bridges when configured) and waits
	// for its SOCKS listener plus "Bootstrapped 100%" before returning.
	TorStatus ensureRunning(const Config &config);
	void stop();
	bool running() const;
	pid_t pid() const;

private:
	pid_t pid_ = -1;
	std::string active_signature_;
	std::string active_log_path_;
};
