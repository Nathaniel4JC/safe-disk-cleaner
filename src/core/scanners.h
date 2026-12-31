// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/model.h"

namespace core {

struct ScanContext
{
    std::string home;
    uint32_t uid = 0;
    std::set<std::string> procs;
    std::set<std::string> snapsRunning;
    std::set<std::string> flatpaksRunning;

    static ScanContext create();
};

// Each scanner only reads; nothing here deletes anything.
Category scanKernels(const ScanContext& ctx);
Category scanPackageCache(const ScanContext& ctx);
Category scanUnusedPackages(const ScanContext& ctx);
Category scanSnaps(const ScanContext& ctx);
Category scanFlatpak(const ScanContext& ctx);
Category scanJournal(const ScanContext& ctx);
Category scanCrashes(const ScanContext& ctx);
Category scanRotatedLogs(const ScanContext& ctx);
Category scanThumbnails(const ScanContext& ctx);
Category scanUserCache(const ScanContext& ctx);
Category scanAppCaches(const ScanContext& ctx);
Category scanTrash(const ScanContext& ctx);

using ScannerFn = Category (*)(const ScanContext&);

struct ScannerInfo
{
    std::string id;
    std::string title;
    std::string icon;
    ScannerFn run;
};

const std::vector<ScannerInfo>& scanners();
Category runScanner(const ScannerInfo& scanner, const ScanContext& ctx);

// Runs every scanner, reporting each category as it finishes. Returns all
// categories in scanner order. Stops early when `cancelled` returns true.
std::vector<Category> scanAll(const ScanContext& ctx,
                              const std::function<void(const Category&)>& onCategory = {},
                              const std::function<bool()>& cancelled = {});

// Parts exposed for tests.
struct JournalFile
{
    std::string path;
    uint64_t size = 0;
    long long mtime = 0;
    bool archived = false;
};
uint64_t journalVacuumEstimate(const std::vector<JournalFile>& files, uint64_t target);
std::optional<std::string> pngThumbUri(const std::string& path);
enum class ThumbnailState {
    Orphan,
    Kept,
    Offline,
};
ThumbnailState thumbnailStatus(const std::optional<std::string>& uri);
std::optional<std::string> removableRoot(const std::string& path);
std::string dateLabel(long long timestamp);
std::string ageLabel(long long timestamp);

} // namespace core
