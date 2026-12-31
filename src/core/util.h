// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace core {

inline constexpr const char* kSafePath = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";

struct CommandResult
{
    bool started = false;
    int exitCode = -1;
    bool timedOut = false;
    std::string out;
    std::string err;

    bool ok() const { return started && !timedOut && exitCode == 0; }
};

// SI units, like GNOME Files and Disks (1 GB = 1,000,000,000 bytes).
std::string humanSize(uint64_t bytes);
std::string humanSize(std::optional<uint64_t> bytes);

// Finds a program in the system search path (not the user's PATH).
std::optional<std::string> which(const std::string& name);

// Runs a command and captures its output. The environment gets a C locale.
CommandResult runCommand(const std::vector<std::string>& argv, int timeoutSeconds = 60,
                         const std::string& stdinText = {}, bool cLocale = true);

// Runs a command, forwarding combined output line by line. Returns its exit
// code, or -1 when it could not start or timed out.
int runStreaming(const std::vector<std::string>& argv, int timeoutSeconds,
                 const std::function<void(const std::string&)>& onLine, bool cLocale = true,
                 std::string* error = nullptr, const std::string& stdinText = {});

// Bytes actually used on disk by a file or folder (like `du -s`). Never
// follows symlinks. Hard-linked files are counted once.
uint64_t diskUsage(const std::string& path, bool oneFilesystem = true);

// Lower-case names of running programs (comm and argv[0] basename).
std::set<std::string> runningProcessNames();
// Names of snaps that currently have a running process.
std::set<std::string> runningSnaps();
// Application IDs of running Flatpak apps.
std::set<std::string> runningFlatpaks();

bool isSystemd();
std::string osPrettyName();
std::string homeDirectory();
uint32_t currentUid();

struct FileSystem
{
    std::string mountpoint;
    std::string device;
    std::string fstype;
    uint64_t total = 0;
    uint64_t used = 0;
    uint64_t free = 0;

    double fraction() const { return total ? double(used) / double(total) : 0.0; }
};

// Real, mounted disk filesystems (/, /home, /boot ...), one per device.
std::vector<FileSystem> filesystems();
uint64_t totalFreeBytes();

// Small filesystem helpers.
std::optional<std::string> readFile(const std::string& path, size_t limit = 4 * 1024 * 1024);
std::string joinPath(const std::string& a, const std::string& b);
std::string baseName(const std::string& path);
std::string dirName(const std::string& path);
std::string trim(const std::string& text);
std::vector<std::string> splitLines(const std::string& text);
bool isDirectory(const std::string& path);
bool isSymlink(const std::string& path);
bool pathExists(const std::string& path);
bool lexists(const std::string& path);

} // namespace core
