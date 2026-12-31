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
#include "core/policy.h"
#include "core/util.h"

namespace core::helper {

// An operation failed validation; nothing was changed.
class Refused : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

class FileNotFoundException : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

// Everything the privileged operations touch, injectable for tests.
struct HelperContext
{
    std::map<std::string, policy::DeleteGroup> deleteGroups;
    std::function<CommandResult(const std::vector<std::string>&, int, bool)> capture;
    std::function<int(const std::vector<std::string>&, int, const std::function<void(const std::string&)>&)> stream;
    std::function<CommandResult(const std::vector<std::string>&)> runAsUser;
    std::function<void(const cutefish::base::json::Value&)> emit;
    std::function<void(const std::string&)> logLine;
    uint32_t euid = 0;
    std::string unameRelease;
    std::string journalConfDir = "/etc/systemd/journald.conf.d";
    std::string journalConf = "/etc/systemd/journald.conf.d/60-safe-disk-cleaner.conf";
    long long now = 0; // 0 means the current time
    std::optional<uint32_t> invokingUid;

    HelperContext();
};

// Executes the validated operations, emitting start/log/done/finished events.
// Returns the number of failed operations.
int runOperations(const cutefish::base::json::Value& operations, HelperContext& ctx);

void opPkgCacheClean(const cutefish::base::json::Value& op, HelperContext& ctx);
void opRemovePackages(const cutefish::base::json::Value& op, HelperContext& ctx);
void opSnapRemoveRevision(const cutefish::base::json::Value& op, HelperContext& ctx);
void opSnapSetRetain(const cutefish::base::json::Value& op, HelperContext& ctx);
void opJournalVacuum(const cutefish::base::json::Value& op, HelperContext& ctx);
void opJournalSetLimit(const cutefish::base::json::Value& op, HelperContext& ctx);
void opFlatpakUninstall(const cutefish::base::json::Value& op, HelperContext& ctx);
void opDeleteFiles(const cutefish::base::json::Value& op, HelperContext& ctx);

// Deletes one regular file inside the group's base folder. Returns bytes freed.
uint64_t safeUnlink(HelperContext& ctx, const std::string& group, const std::string& path);
std::string flatpakUnusedAsInvokingUser(const HelperContext& ctx);
std::string whyFailed(const CommandResult& res, int limit = 5);

// Full privileged entry point: reads {"operations":[...]} from `input`,
// writes JSON events with `emit`, returns the helper's exit code.
int runHelperRequest(const std::string& input, HelperContext& ctx);

} // namespace core::helper
