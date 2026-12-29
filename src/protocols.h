#pragma once
#include <string>

struct ProtocolSettings {
	bool ftp = true;
	bool sftp = true;
	bool gopher = true;
	bool gemini = true;
	bool spartan = true;
	bool finger = true;
	bool file = true;
	bool smb = true;
	bool directory_listing = true;
	bool show_hidden_files = true;

	// Returns false only for a known protocol family that has been disabled.
	// HTTP(S) and unknown schemes stay allowed so the transport can handle them.
	bool allows(const std::string &scheme) const {
		std::string lowered = scheme;
		for (char &c : lowered) {
			if (c >= 'A' && c <= 'Z') {
				c = static_cast<char>(c - 'A' + 'a');
			}
		}
		if (lowered == "ftp" || lowered == "ftps") {
			return ftp;
		}
		if (lowered == "sftp" || lowered == "scp") {
			return sftp;
		}
		if (lowered == "gopher" || lowered == "gophers") {
			return gopher;
		}
		if (lowered == "gemini") {
			return gemini;
		}
		if (lowered == "spartan") {
			return spartan;
		}
		if (lowered == "finger") {
			return finger;
		}
		if (lowered == "file") {
			return file;
		}
		if (lowered == "smb") {
			return smb;
		}
		return true;
	}
};
