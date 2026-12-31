// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "base/json.h"
#include "core/model.h"

namespace core {

struct PlanEntry
{
    std::string category;
    std::string itemTitle;
    uint64_t size = 0;
};

struct UserDelete
{
    std::string base;
    std::vector<std::string> paths;
};

struct Plan
{
    std::vector<PlanEntry> entries;
    std::vector<cutefish::base::json::Value> rootOps;
    std::vector<UserDelete> userDeletes;
    std::vector<std::string> flatpakUserRefs;

    uint64_t size() const;
    bool needsAdmin() const { return !rootOps.empty(); }
    bool isEmpty() const { return rootOps.empty() && userDeletes.empty() && flatpakUserRefs.empty(); }
    std::vector<std::string> preview() const;
};

uint64_t itemSize(const Item& item, std::optional<int> choice);

// selected / choices are keyed by "<category>/<item>". Building a plan never
// modifies the scanned items.
Plan buildPlan(const std::vector<Category>& categories, const std::map<std::string, bool>& selected,
               const std::map<std::string, int>& choices);

// Thrown when a path is outside the folder it may be deleted from.
class UnsafePath : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

// Deletes a file or folder that must be inside `base`. Never follows symlinks.
// Returns the bytes it occupied. Throws UnsafePath or std::runtime_error.
uint64_t safeRemove(const std::string& path, const std::string& base);

using Log = std::function<void(const std::string&)>;

struct RootOpsResult
{
    int failures = 0;
    std::vector<std::string> errors;
};
RootOpsResult runRootOps(const std::vector<cutefish::base::json::Value>& ops, const Log& log);

struct CleanupResult
{
    uint64_t freed = 0;
    std::vector<std::string> errors;
};
CleanupResult execute(const Plan& plan, const Log& log);

// The privileged helper belonging to this installation.
std::optional<std::string> helperProgram();

} // namespace core
