// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "base/json.h"

namespace core::policy {

// A rotated log is never written to again. Anything changed within this many
// seconds is treated as a live log and left alone.
inline constexpr int kLiveLogSeconds = 3600;
inline constexpr size_t kMaxHelperInput = 8 * 1024 * 1024;

inline const std::vector<std::string> kJournalVacuumSizes {"100M", "200M", "500M", "1G"};
inline const std::vector<std::string> kJournalLimits {"200M", "500M", "1G", "2G", "default"};
inline const std::vector<std::string> kPackageManagers {"apt", "dnf", "pacman", "zypper"};

bool sizeOk(const std::string& value, const std::vector<std::string>& allowed);

// Name / value validators shared by the app and the privileged helper.
bool isAptPackage(const std::string& value);
bool isGenericPackage(const std::string& value);
bool isSnapName(const std::string& value);
bool isSnapRevision(const std::string& value);
bool isFlatpakRef(const std::string& value);
bool isRotatedLogName(const std::string& value);
bool isApportCrashName(const std::string& value);
bool isCoredumpName(const std::string& value);

// Kernels (Debian / Ubuntu).
std::optional<std::string> kernelVersionOfPackage(const std::string& package);
std::optional<std::string> runningKernelVersion(const std::string& unameRelease);
std::vector<int> kernelSortKey(const std::string& version);

struct KernelPlan
{
    std::set<std::string> keep;
    std::set<std::string> removable;
};
// Always keeps the running kernel, the newest installed kernel, any kernel on
// hold, and enough others that at least two bootable kernels remain.
KernelPlan planKernels(const std::set<std::string>& installed, const std::optional<std::string>& running,
                       const std::set<std::string>& held = {});

// Parsers for command output (LC_ALL=C).
std::vector<std::string> parseAptSimulation(const std::string& output);

struct SnapRow
{
    std::string name;
    std::string version;
    std::string rev;
    std::string notes;
};
std::vector<SnapRow> parseSnapListAll(const std::string& output);

struct FlatpakRow
{
    std::string id;
    std::optional<std::string> arch;
    std::string branch;
};
std::vector<FlatpakRow> parseFlatpakUnused(const std::string& output);
bool flatpakRefIn(const std::string& ref, const std::vector<FlatpakRow>& rows);

// "1.2 GB", "345.6 MB", "512M", "1.23 MiB", "12.0 kB" -> bytes.
std::optional<uint64_t> parseSize(const std::string& text);

// The commands an operation runs, as the user should see them.
std::vector<std::string> previewOp(const cutefish::base::json::Value& op);

// Files the helper may delete, grouped so each group has one fixed base dir.
struct DeleteGroup
{
    std::string base;
    std::regex nameRe;
    bool allowSubdirs = false;
};
const std::map<std::string, DeleteGroup>& deleteGroups();

} // namespace core::policy
