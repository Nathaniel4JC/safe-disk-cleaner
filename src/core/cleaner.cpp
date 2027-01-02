// SPDX-License-Identifier: MIT
#include "core/cleaner.h"

#include "core/cache_info.h"
#include "core/policy.h"
#include "core/util.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

using cutefish::base::json::Value;

namespace core {
namespace {

void setMember(Value& object, const std::string& key, Value value)
{
    Value::Object members;
    bool replaced = false;
    for (const auto& member : object.toObject()) {
        if (member.first == key) {
            members.emplace_back(key, std::move(value));
            replaced = true;
        } else {
            members.push_back(member);
        }
    }
    if (!replaced)
        members.emplace_back(key, std::move(value));
    object = Value::object(std::move(members));
}

std::string identityOf(const Value& op, const std::string& mergeKey)
{
    Value copy = Value::object({});
    for (const auto& member : op.toObject()) {
        if (!mergeKey.empty() && member.first == mergeKey)
            continue;
        setMember(copy, member.first, member.second);
    }
    return copy.serialize();
}

std::vector<std::string> listOf(const Value& value)
{
    std::vector<std::string> out;
    for (const Value& item : value.toArray())
        out.push_back(item.toString());
    return out;
}

Value arrayOf(const std::vector<std::string>& items)
{
    Value::Array array;
    for (const std::string& item : items)
        array.emplace_back(item);
    return Value(std::move(array));
}

std::string toLower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::string rstripSlash(std::string path)
{
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();
    return path;
}

std::string joinLines(const std::vector<std::string>& lines, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i)
            out += sep;
        out += lines[i];
    }
    return out;
}

std::vector<std::string> splitPath(const std::string& path)
{
    std::vector<std::string> parts;
    std::string current;
    for (char c : path) {
        if (c == '/') {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty())
        parts.push_back(current);
    return parts;
}

} // namespace

uint64_t itemSize(const Item& item, std::optional<int> choice)
{
    if (item.choices.empty())
        return item.size;
    return item.chosenSize(choice.value_or(item.defaultChoice));
}

Plan buildPlan(const std::vector<Category>& categories, const std::map<std::string, bool>& selected,
               const std::map<std::string, int>& choices)
{
    Plan plan;
    struct Merged
    {
        std::string identity;
        size_t index = 0;
    };
    std::vector<Merged> mergedRoots;

    for (const Category& category : categories) {
        for (const Item& item : category.items) {
            const std::string key = category.id + "/" + item.id;
            const auto selectedIt = selected.find(key);
            if (selectedIt == selected.end() || !selectedIt->second || item.blocked)
                continue;
            std::optional<int> choice;
            if (!item.choices.empty()) {
                const auto choiceIt = choices.find(key);
                choice = choiceIt != choices.end() ? choiceIt->second : item.defaultChoice;
            }
            plan.entries.push_back({category.title, item.title, itemSize(item, choice)});
            const Action& action = item.action;
            if (action.kind == ActionKind::Root) {
                Value op = action.op;
                if (choice && *choice >= 0 && size_t(*choice) < item.choices.size())
                    setMember(op, "size", Value(item.choices[size_t(*choice)].value));
                if (!action.merge.empty() && op.contains(action.merge) && op[action.merge].isArray()) {
                    const std::string identity = identityOf(op, action.merge);
                    bool merged = false;
                    for (const Merged& existing : mergedRoots) {
                        if (existing.identity != identity)
                            continue;
                        Value& target = plan.rootOps[existing.index];
                        std::vector<std::string> combined = listOf(target[action.merge]);
                        const std::vector<std::string> extra = listOf(op[action.merge]);
                        combined.insert(combined.end(), extra.begin(), extra.end());
                        setMember(target, action.merge, arrayOf(combined));
                        merged = true;
                        break;
                    }
                    if (merged)
                        continue;
                    mergedRoots.push_back({identity, plan.rootOps.size()});
                }
                plan.rootOps.push_back(std::move(op));
            } else if (action.kind == ActionKind::UserDelete) {
                bool merged = false;
                for (UserDelete& existing : plan.userDeletes) {
                    if (existing.base == action.base) {
                        existing.paths.insert(existing.paths.end(), action.paths.begin(), action.paths.end());
                        merged = true;
                        break;
                    }
                }
                if (!merged)
                    plan.userDeletes.push_back({action.base, action.paths});
            } else if (action.kind == ActionKind::FlatpakUser) {
                plan.flatpakUserRefs.insert(plan.flatpakUserRefs.end(), action.refs.begin(), action.refs.end());
            }
        }
    }
    return plan;
}

uint64_t Plan::size() const
{
    uint64_t sum = 0;
    for (const PlanEntry& entry : entries)
        sum += entry.size;
    return sum;
}

std::vector<std::string> Plan::preview() const
{
    std::vector<std::string> lines;
    for (const UserDelete& deletion : userDeletes) {
        if (deletion.paths.size() <= 3) {
            for (const std::string& path : deletion.paths)
                lines.push_back("delete " + path);
        } else {
            lines.push_back("delete " + std::to_string(deletion.paths.size()) + " files/folders in " + deletion.base);
        }
    }
    if (!flatpakUserRefs.empty())
        lines.push_back("flatpak uninstall --user --noninteractive " + joinLines(flatpakUserRefs, " "));
    for (const Value& op : rootOps) {
        for (const std::string& line : policy::previewOp(op))
            lines.push_back("[admin] " + line);
    }
    return lines;
}

uint64_t safeRemove(const std::string& path, const std::string& base)
{
    char* baseResolved = ::realpath(base.c_str(), nullptr);
    if (!baseResolved)
        throw UnsafePath("cannot resolve " + base);
    std::string baseReal = baseResolved;
    std::free(baseResolved);

    const std::string parent = dirName(path);
    char* parentResolved = ::realpath(parent.c_str(), nullptr);
    if (!parentResolved) {
        if (!lexists(path))
            return 0;
        throw UnsafePath("cannot resolve " + parent);
    }
    std::string parentReal = parentResolved;
    std::free(parentResolved);

    if (parentReal != baseReal && parentReal.rfind(baseReal + "/", 0) != 0)
        throw UnsafePath(path + " is outside " + base);

    const std::string name = baseName(path);
    if (name.empty() || name == "." || name == ".." || name == "/")
        throw UnsafePath("bad path " + path);
    const std::string target = joinPath(parentReal, name);
    if (!lexists(target))
        return 0;

    const uint64_t size = diskUsage(target);
    struct stat st {};
    if (::lstat(target.c_str(), &st) != 0)
        throw std::runtime_error(std::strerror(errno));
    if (S_ISDIR(st.st_mode)) {
        std::error_code error;
        std::filesystem::remove_all(target, error);
        if (error)
            throw std::runtime_error(error.message());
    } else {
        if (::unlink(target.c_str()) != 0)
            throw std::runtime_error(std::strerror(errno));
    }
    return size;
}

std::optional<std::string> helperProgram()
{
    if (const char* overridePath = std::getenv("SDC_HELPER"); overridePath && *overridePath) {
        if (::access(overridePath, X_OK) == 0)
            return overridePath;
        return std::nullopt;
    }
    std::error_code error;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        // Beside the executable (build folder, AppImage-style layouts).
        const auto beside = self.parent_path() / "safe-disk-cleaner-helper";
        if (::access(beside.c_str(), X_OK) == 0)
            return beside.string();
        // The installed layout: <prefix>/bin/safe-disk-cleaner pairs with
        // <prefix>/libexec/safe-disk-cleaner-helper.
        const auto inPrefix = self.parent_path().parent_path() / "libexec" / "safe-disk-cleaner-helper";
        if (::access(inPrefix.c_str(), X_OK) == 0)
            return inPrefix.string();
    }
#ifdef SDC_HELPER_PATH
    if (::access(SDC_HELPER_PATH, X_OK) == 0)
        return std::string(SDC_HELPER_PATH);
#endif
    // Last resort: the polkit policy's standard location.
    if (::access("/usr/libexec/safe-disk-cleaner-helper", X_OK) == 0)
        return std::string("/usr/libexec/safe-disk-cleaner-helper");
    return std::nullopt;
}

RootOpsResult runRootOps(const std::vector<Value>& ops, const Log& log)
{
    RootOpsResult result;
    const auto pkexec = which("pkexec");
    if (!pkexec) {
        result.failures = int(ops.size());
        result.errors.push_back("pkexec (package “pkexec” or “polkit”) is not installed, so administrator tasks "
                                "can't run.");
        return result;
    }
    const auto helper = helperProgram();
    if (!helper) {
        result.failures = int(ops.size());
        result.errors.push_back("The privileged helper is not installed, so administrator tasks can't run.");
        return result;
    }
    Value::Array operationArray;
    for (const Value& op : ops)
        operationArray.push_back(op);
    const std::string request = Value::object({{"operations", Value(std::move(operationArray))}}).serialize();

    if (log)
        log("Asking for your password…");

    int failures = 0;
    std::vector<std::string> errors;
    bool finished = false;
    std::vector<std::string> rawLines;
    std::string pending;
    const auto handleLine = [&](const std::string& line) {
        rawLines.push_back(line);
        if (rawLines.size() > 40)
            rawLines.erase(rawLines.begin());
        const auto parsed = Value::parse(line);
        if (!parsed || !parsed->isObject())
            return;
        const Value& ev = *parsed;
        const std::string kind = ev["event"].toString();
        if (kind == "start") {
            const int idx = int(ev["index"].toInt(-1));
            std::vector<std::string> lines;
            if (idx >= 0 && size_t(idx) < ops.size())
                lines = policy::previewOp(ops[size_t(idx)]);
            std::string shown = lines.empty() ? ev["op"].toString() : lines.front();
            if (log)
                log("→ " + shown);
        } else if (kind == "log") {
            if (log)
                log("   " + ev["line"].toString());
        } else if (kind == "done") {
            if (!ev["ok"].toBool(false)) {
                ++failures;
                std::string error = ev["error"].toString("failed");
                if (error.empty())
                    error = "failed";
                errors.push_back(error);
                if (log)
                    log("   ✗ " + error);
            }
        } else if (kind == "fatal") {
            std::string error = ev["error"].toString("failed");
            if (error.empty())
                error = "failed";
            errors.push_back(error);
            if (log)
                log("✗ " + error);
        } else if (kind == "finished") {
            finished = true;
        }
    };

    const int exitCode = runStreaming({*pkexec, *helper}, 3600,
            [&](const std::string& line) {
                pending += line;
                pending.push_back('\n');
                size_t newline = 0;
                while ((newline = pending.find('\n')) != std::string::npos) {
                    const std::string complete = pending.substr(0, newline);
                    pending.erase(0, newline + 1);
                    if (!complete.empty())
                        handleLine(complete);
                }
            },
            false, nullptr, request);

    if (exitCode == 126 || exitCode == 127) {
        if (!finished) {
            result.failures = int(ops.size());
            result.errors.push_back(
                    "Administrator tasks were skipped: the password prompt was cancelled or not allowed.");
            return result;
        }
    }
    if (!finished) {
        std::string tail;
        for (const std::string& line : rawLines) {
            if (!line.empty())
                tail += (tail.empty() ? "" : "\n") + line;
        }
        if (tail.size() > 300)
            tail = tail.substr(tail.size() - 300);
        errors.push_back("The helper stopped unexpectedly. " + trim(tail));
        failures = std::max(failures, 1);
    }
    result.failures = failures;
    result.errors = std::move(errors);
    return result;
}

CleanupResult execute(const Plan& plan, const Log& log)
{
    CleanupResult result;
    const uint64_t before = totalFreeBytes();
    const std::set<std::string> procs = runningProcessNames();
    const std::set<std::string> snaps = runningSnaps();
    const std::set<std::string> flatpaks = which("flatpak") ? runningFlatpaks() : std::set<std::string> {};

    for (const UserDelete& deletion : plan.userDeletes) {
        const std::string& base = deletion.base;
        if (log)
            log("→ Deleting " + std::to_string(deletion.paths.size()) + " item(s) in " + base);
        int done = 0;
        for (const std::string& path : deletion.paths) {
            const std::string name = baseName(path);
            if (base.size() >= 6 && base.compare(base.size() - 6, 6, "/.cache") == 0) {
                std::vector<std::string> watch;
                const auto known = knownCaches().find(name);
                if (known != knownCaches().end())
                    watch = known->second.processes;
                else
                    watch.push_back(toLower(name));
                std::string busy;
                for (const std::string& program : watch) {
                    if (procs.count(toLower(program))) {
                        busy = program;
                        break;
                    }
                }
                if (!busy.empty()) {
                    if (log)
                        log("   skipped " + path + ": " + busy + " is running");
                    continue;
                }
            }
            if (path.find("/.var/app/") != std::string::npos && flatpaks.count(baseName(base))) {
                if (log)
                    log("   skipped " + path + ": the app is running");
                continue;
            }
            if (path.find("/snap/") != std::string::npos) {
                const std::vector<std::string> parts = splitPath(rstripSlash(base));
                if (parts.size() >= 2 && snaps.count(parts[parts.size() - 2])) {
                    if (log)
                        log("   skipped " + path + ": the app is running");
                    continue;
                }
            }
            try {
                safeRemove(path, base);
                ++done;
            } catch (const std::exception& error) {
                result.errors.push_back(path + ": " + error.what());
                if (log)
                    log("   ✗ " + path + ": " + error.what());
            }
        }
        if (log)
            log("   deleted " + std::to_string(done));
    }

    if (!plan.flatpakUserRefs.empty()) {
        std::vector<std::string> argv = {which("flatpak").value_or("flatpak"), "uninstall", "--user",
                                         "--noninteractive"};
        argv.insert(argv.end(), plan.flatpakUserRefs.begin(), plan.flatpakUserRefs.end());
        if (log)
            log("→ " + joinLines(std::vector<std::string>(argv.begin() + 1, argv.end()), " "));
        const CommandResult res = runCommand(argv, 1800);
        if (log && res.started) {
            for (const std::string& raw : splitLines(res.out + "\n" + res.err)) {
                const std::string line = trim(raw);
                if (!line.empty())
                    log("   " + line);
            }
        }
        if (!res.ok())
            result.errors.push_back("Removing your personal Flatpak runtimes failed.");
    }

    if (!plan.rootOps.empty()) {
        const RootOpsResult root = runRootOps(plan.rootOps, log);
        result.errors.insert(result.errors.end(), root.errors.begin(), root.errors.end());
    }

    ::sync();
    const uint64_t after = totalFreeBytes();
    result.freed = after > before ? after - before : 0;
    return result;
}

} // namespace core
