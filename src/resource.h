#pragma once
#include <cstdio>
#include <netdb.h>
#include <string>
#include <unistd.h>

// RAII guard for a raw file descriptor.
class FdGuard {
public:
	explicit FdGuard(int fd) : fd_(fd) {}
	~FdGuard() { close(); }
	int close() {
		if (fd_ < 0) {
			return 0;
		}
		int result = ::close(fd_);
		fd_ = -1;
		return result;
	}
	int get() const { return fd_; }
	void release() { fd_ = -1; }
private:
	int fd_ = -1;
};

// RAII guard that unlinks a temporary path unless it is released.
class TempPathGuard {
public:
	explicit TempPathGuard(const std::string &path) : path_(path) {}
	~TempPathGuard() {
		if (!released_) {
			::unlink(path_.c_str());
		}
	}
	void release() { released_ = true; }
	const std::string &path() const { return path_; }
private:
	std::string path_;
	bool released_ = false;
};

// RAII guard for a stdio stream.
class FileGuard {
public:
	explicit FileGuard(FILE *file) : file_(file) {}
	~FileGuard() { if (file_ != nullptr) { std::fclose(file_); } }
	int close() {
		if (file_ == nullptr) {
			return 0;
		}
		int result = std::fclose(file_);
		file_ = nullptr;
		return result;
	}
	FILE *get() const { return file_; }
	void release() { file_ = nullptr; }
private:
	FILE *file_ = nullptr;
};

// RAII guard for addrinfo results.
class AddrInfoGuard {
public:
	explicit AddrInfoGuard(addrinfo *addresses) : addresses_(addresses) {}
	~AddrInfoGuard() {
		if (addresses_ != nullptr) {
			::freeaddrinfo(addresses_);
		}
	}
	void release() { addresses_ = nullptr; }
	addrinfo *get() const { return addresses_; }
private:
	addrinfo *addresses_ = nullptr;
};
