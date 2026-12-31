// SPDX-License-Identifier: MIT
#include "core/helper_ops.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <regex>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <unistd.h>

using cutefish::base::json::Value;

namespace core::helper {
namespace {

std::string trim(const std::string& text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    return text.substr(begin, end - begin);
}

std::vector<std::string> linesOf(const std::string& text)
{
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

std::string join(const std::vector<std::string>& items, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i)
            out += sep;
        out += items[i];
    }
    return out;
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::string stripArch(const std::string& name)
{
    return name.substr(0, name.find(':'));
}

std::set<std::string> stripArchs(const std::vector<std::string>& names)
{
    std::set<std::string> out;
    for (const std::string& name : names)
        out.insert(stripArch(name));
    return out;
}

std::set<std::string> stripArchs(const std::set<std::string>& names)
{
    std::set<std::string> out;
    for (const std::string& name : names)
        out.insert(stripArch(name));
    return out;
}

std::string joinedSet(const std::set<std::string>& values)
{
    return join(std::vector<std::string>(values.begin(), values.end()), ", ");
}

std::string requireExe(const std::string& name)
{
    const auto path = which(name);
    if (!path)
        throw Refused(name + " is not installed");
    return *path;
}

CommandResult capture(HelperContext& ctx, const std::vector<std::string>& argv, int timeout = 300,
                      bool cLocale = false)
{
    requireExe(argv[0]);
    return ctx.capture(argv, timeout, cLocale);
}

int stream(HelperContext& ctx, const std::vector<std::string>& argv, int timeout = 3600)
{
    requireExe(argv[0]);
    if (ctx.logLine)
        ctx.logLine("$ " + join(argv, " "));
    return ctx.stream(argv, timeout, [&ctx](const std::string& line) {
        const std::string trimmed = trim(line);
        if (!trimmed.empty() && ctx.logLine)
            ctx.logLine(trimmed);
    });
}

void checkRc(int code, const std::string& what)
{
    if (code != 0)
        throw std::runtime_error(what + " failed (exit code " + std::to_string(code) + ")");
}

std::string lexicalNormalize(const std::string& path)
{
    std::vector<std::string> parts;
    const bool absolute = !path.empty() && path[0] == '/';
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = path.find('/', start);
        const std::string part = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == ".") {
            // skip
        } else if (part == "..") {
            if (!parts.empty() && parts.back() != "..")
                parts.pop_back();
            else if (!absolute)
                parts.push_back("..");
        } else {
            parts.push_back(part);
        }
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    std::string out = absolute ? "/" : "";
    out += join(parts, "/");
    return out.empty() ? "." : out;
}

std::vector<std::string> splitChar(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t pos = text.find(separator, start);
        parts.push_back(text.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
        if (pos == std::string::npos)
            break;
        start = pos + 1;
    }
    return parts;
}

bool isAllDigits(const std::string& text)
{
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); });
}

std::map<std::string, std::string> aptInstalled(HelperContext& ctx)
{
    const CommandResult res = capture(ctx, {"dpkg-query", "-W", "-f=${db:Status-Abbrev}\t${Package}\n"});
    std::map<std::string, std::string> installed;
    for (const std::string& line : linesOf(res.out)) {
        const size_t tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        installed[line.substr(tab + 1)] = line.substr(0, tab);
    }
    return installed;
}

std::set<std::string> aptRemovableKernelPackages(HelperContext& ctx)
{
    std::map<std::string, std::vector<std::string>> byVersion;
    std::set<std::string> held;
    for (const auto& [pkg, status] : aptInstalled(ctx)) {
        if (status.size() < 2 || status[1] != 'i')
            continue;
        const auto version = policy::kernelVersionOfPackage(pkg);
        if (!version)
            continue;
        byVersion[*version].push_back(pkg);
        if (status[0] == 'h')
            held.insert(*version);
    }
    const auto running = policy::runningKernelVersion(ctx.unameRelease);
    std::set<std::string> versions;
    for (const auto& [version, _] : byVersion)
        versions.insert(version);
    const policy::KernelPlan plan = policy::planKernels(versions, running, held);
    std::set<std::string> packages;
    for (const std::string& version : plan.removable) {
        for (const std::string& pkg : byVersion[version])
            packages.insert(pkg);
    }
    return packages;
}

std::set<std::string> aptAutoremovable(HelperContext& ctx)
{
    const CommandResult res = capture(ctx, {"apt-get", "-s", "autoremove"});
    if (res.exitCode != 0)
        throw Refused("APT could not compute the list of unused packages");
    const std::vector<std::string> names = policy::parseAptSimulation(res.out);
    return std::set<std::string>(names.begin(), names.end());
}

const std::regex& flatpakDeclinedRe()
{
    static const std::regex re(R"(Proceed with these changes to the [^\n]*\[Y/n\]: n\s*$)");
    return re;
}

void emitEvent(HelperContext& ctx, Value::Object members)
{
    if (ctx.emit)
        ctx.emit(Value::object(std::move(members)));
}

} // namespace

HelperContext::HelperContext()
{
    deleteGroups = policy::deleteGroups();
    capture = [](const std::vector<std::string>& argv, int timeout, bool cLocale) {
        return runCommand(argv, timeout, {}, cLocale);
    };
    stream = [](const std::vector<std::string>& argv, int timeout,
                const std::function<void(const std::string&)>& onLine) {
        return runStreaming(argv, timeout, onLine, false);
    };
    runAsUser = [](const std::vector<std::string>& argv) { return runCommand(argv, 300, {}, false); };
    emit = [](const Value& event) {
        const std::string line = event.serialize();
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    };
    logLine = [this](const std::string& line) { emitEvent(*this, {{"event", "log"}, {"line", line}}); };
    euid = uint32_t(::geteuid());
    struct utsname name {};
    if (::uname(&name) == 0)
        unameRelease = name.release;
    if (const char* uid = std::getenv("PKEXEC_UID"); uid && *uid && isAllDigits(uid)) {
        invokingUid = uint32_t(std::strtoul(uid, nullptr, 10));
    }
}

std::string whyFailed(const CommandResult& res, int limit)
{
    std::vector<std::string> lines;
    for (const std::string& source : {res.err, res.out}) {
        for (const std::string& raw : linesOf(source)) {
            const std::string line = trim(raw);
            const std::string low = lower(line);
            if (low.rfind("error", 0) == 0 || low.rfind(":: ", 0) == 0 || low.rfind("warning", 0) == 0) {
                std::string clipped = line.substr(0, 300);
                if (std::find(lines.begin(), lines.end(), clipped) == lines.end())
                    lines.push_back(std::move(clipped));
            }
        }
    }
    if (lines.empty()) {
        std::vector<std::string> tail;
        for (const std::string& raw : linesOf(res.err)) {
            const std::string line = trim(raw);
            if (!line.empty())
                tail.push_back(line.substr(0, 300));
        }
        if (tail.size() > 2)
            tail.erase(tail.begin(), tail.end() - 2);
        lines = tail;
    }
    if (int(lines.size()) > limit)
        lines.resize(size_t(limit));
    if (lines.empty())
        return "exit code " + std::to_string(res.exitCode) + ", no error message";
    return join(lines, " — ");
}

// ===========================================================================
// Package manager operations
// ===========================================================================

void opPkgCacheClean(const Value& op, HelperContext& ctx)
{
    const std::string mgr = op["manager"].toString();
    if (std::find(policy::kPackageManagers.begin(), policy::kPackageManagers.end(), mgr)
        == policy::kPackageManagers.end())
        throw Refused("unknown package manager");
    if (mgr == "apt") {
        checkRc(stream(ctx, {"apt-get", "clean"}), "apt-get clean");
    } else if (mgr == "dnf") {
        checkRc(stream(ctx, {"dnf", "clean", "packages"}), "dnf clean");
    } else if (mgr == "pacman") {
        checkRc(stream(ctx, {"paccache", "-rk2"}), "paccache");
        checkRc(stream(ctx, {"paccache", "-ruk0"}), "paccache");
    } else if (mgr == "zypper") {
        checkRc(stream(ctx, {"zypper", "--non-interactive", "clean"}), "zypper clean");
    }
}

void opRemovePackages(const Value& op, HelperContext& ctx)
{
    const std::string mgr = op["manager"].toString();
    const std::string purpose = op["purpose"].toString();
    const Value& packagesValue = op["packages"];
    if (!packagesValue.isArray() || packagesValue.size() == 0 || packagesValue.size() > 2000)
        throw Refused("no packages given");
    if (purpose != "autoremove" && purpose != "kernels")
        throw Refused("unknown purpose");
    if (purpose == "kernels" && mgr != "apt")
        throw Refused("kernel cleaning is only supported with APT");
    std::vector<std::string> pkgs;
    for (const Value& value : packagesValue.toArray()) {
        if (!value.isString())
            throw Refused("invalid package name");
        const std::string package = value.toString();
        const bool valid = mgr == "apt" ? policy::isAptPackage(package) : policy::isGenericPackage(package);
        if (!valid)
            throw Refused("invalid package name: '" + package + "'");
        pkgs.push_back(package);
    }
    const std::set<std::string> wanted(pkgs.begin(), pkgs.end());

    if (mgr == "apt") {
        const std::set<std::string> allowed = purpose == "kernels" ? aptRemovableKernelPackages(ctx)
                                                                   : aptAutoremovable(ctx);
        if (purpose == "kernels") {
            const auto running = policy::runningKernelVersion(ctx.unameRelease);
            for (const std::string& package : wanted) {
                if (running && policy::kernelVersionOfPackage(package) == running)
                    throw Refused(package + " belongs to the running kernel");
            }
        }
        const std::set<std::string> allowedStripped = stripArchs(allowed);
        const std::set<std::string> wantedStripped = stripArchs(wanted);
        std::set<std::string> missing;
        for (const std::string& package : wantedStripped) {
            if (!allowedStripped.count(package))
                missing.insert(package);
        }
        if (!missing.empty())
            throw Refused("no longer safe to remove (system changed since the scan): " + joinedSet(missing));
        const std::string verb = purpose == "kernels" ? "purge" : "remove";
        std::vector<std::string> simArgv = {"apt-get", "-s", verb};
        simArgv.insert(simArgv.end(), pkgs.begin(), pkgs.end());
        const CommandResult sim = capture(ctx, simArgv);
        if (sim.exitCode != 0) {
            std::vector<std::string> stderrLines;
            for (const std::string& raw : linesOf(sim.err)) {
                const std::string line = trim(raw);
                if (!line.empty())
                    stderrLines.push_back(line);
            }
            throw Refused("APT dry run failed: " + (stderrLines.empty() ? std::string("?") : stderrLines.back()));
        }
        std::set<std::string> extra = stripArchs(policy::parseAptSimulation(sim.out));
        for (const std::string& package : wantedStripped)
            extra.erase(package);
        if (!extra.empty())
            throw Refused("APT would also remove packages you didn't select: " + joinedSet(extra));
        ::setenv("DEBIAN_FRONTEND", "noninteractive", 1);
        std::vector<std::string> runArgv = {"apt-get", verb, "-y"};
        runArgv.insert(runArgv.end(), pkgs.begin(), pkgs.end());
        checkRc(stream(ctx, runArgv), "apt-get " + verb);
    } else if (mgr == "dnf") {
        const CommandResult res = capture(ctx, {"dnf", "repoquery", "--unneeded", "--installed", "--queryformat",
                                                "%{name}\n"});
        std::set<std::string> allowed;
        for (const std::string& raw : linesOf(res.out)) {
            const std::string name = trim(raw);
            if (!name.empty())
                allowed.insert(name);
        }
        std::set<std::string> missing;
        for (const std::string& package : wanted) {
            if (!allowed.count(package))
                missing.insert(package);
        }
        if (!missing.empty())
            throw Refused("no longer unneeded: " + joinedSet(missing));
        std::vector<std::string> runArgv = {"dnf", "remove", "-y"};
        runArgv.insert(runArgv.end(), pkgs.begin(), pkgs.end());
        checkRc(stream(ctx, runArgv), "dnf remove");
    } else if (mgr == "pacman") {
        const CommandResult res = capture(ctx, {"pacman", "-Qdtq"}, 300, true);
        std::set<std::string> allowed;
        for (const std::string& raw : linesOf(res.out)) {
            const std::string name = trim(raw);
            if (!name.empty())
                allowed.insert(name);
        }
        std::set<std::string> missing;
        for (const std::string& package : wanted) {
            if (!allowed.count(package))
                missing.insert(package);
        }
        if (!missing.empty())
            throw Refused("no longer orphaned: " + joinedSet(missing));
        std::vector<std::string> simArgv = {"pacman", "-R", "--print", "--print-format", "%n"};
        simArgv.insert(simArgv.end(), pkgs.begin(), pkgs.end());
        const CommandResult sim = capture(ctx, simArgv, 300, true);
        if (sim.exitCode != 0)
            throw Refused("pacman's dry run failed: " + whyFailed(sim));
        std::set<std::string> extra;
        for (const std::string& raw : linesOf(sim.out)) {
            const std::string name = trim(raw);
            if (!name.empty() && !wanted.count(name))
                extra.insert(name);
        }
        if (!extra.empty())
            throw Refused("pacman would also remove packages you didn't select: " + joinedSet(extra));
        std::vector<std::string> runArgv = {"pacman", "-R", "--noconfirm"};
        runArgv.insert(runArgv.end(), pkgs.begin(), pkgs.end());
        checkRc(stream(ctx, runArgv), "pacman -R");
    } else {
        throw Refused("unknown package manager");
    }
}

// ===========================================================================
// Snap
// ===========================================================================

void opSnapRemoveRevision(const Value& op, HelperContext& ctx)
{
    const std::string name = op["name"].toString();
    const std::string rev = op["revision"].toString();
    if (!policy::isSnapName(name) || !policy::isSnapRevision(rev))
        throw Refused("invalid snap name or revision");
    const CommandResult res = capture(ctx, {"snap", "list", "--all", name});
    bool disabled = false;
    for (const policy::SnapRow& row : policy::parseSnapListAll(res.out)) {
        if (row.name != name || row.rev != rev)
            continue;
        const std::vector<std::string> notes = splitChar(row.notes, ',');
        if (std::find(notes.begin(), notes.end(), "disabled") != notes.end())
            disabled = true;
    }
    if (!disabled)
        throw Refused(name + " revision " + rev + " is not a disabled (old) revision anymore");
    checkRc(stream(ctx, {"snap", "remove", name, "--revision=" + rev}), "snap remove");
}

void opSnapSetRetain(const Value& op, HelperContext& ctx)
{
    const std::string value = op["value"].toString();
    if (value != "2" && value != "3")
        throw Refused("refresh.retain must be 2 or 3");
    checkRc(stream(ctx, {"snap", "set", "system", "refresh.retain=" + value}), "snap set");
}

// ===========================================================================
// Journal
// ===========================================================================

void opJournalVacuum(const Value& op, HelperContext& ctx)
{
    const std::string size = op["size"].toString();
    if (!policy::sizeOk(size, policy::kJournalVacuumSizes))
        throw Refused("unsupported journal size");
    checkRc(stream(ctx, {"journalctl", "--vacuum-size=" + size}), "journalctl --vacuum-size");
}

void opJournalSetLimit(const Value& op, HelperContext& ctx)
{
    const std::string size = op["size"].toString();
    if (!policy::sizeOk(size, policy::kJournalLimits))
        throw Refused("unsupported journal limit");
    const std::string path = ctx.journalConf;
    if (size == "default") {
        if (lexists(path)) {
            if (::unlink(path.c_str()) != 0)
                throw std::runtime_error(std::string("cannot remove ") + path + ": " + std::strerror(errno));
            if (ctx.logLine)
                ctx.logLine("Removed " + path);
        }
    } else {
        std::error_code error;
        std::filesystem::create_directories(ctx.journalConfDir, error);
        if (error)
            throw std::runtime_error(error.message());
        const std::string tmp = path + ".tmp";
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
        if (fd < 0)
            throw std::runtime_error(std::string("cannot write ") + tmp + ": " + std::strerror(errno));
        const std::string content = "# Written by Safe Disk Cleaner. Delete this file to go back to the default.\n"
                                    "[Journal]\nSystemMaxUse="
                + size + "\n";
        size_t written = 0;
        while (written < content.size()) {
            const ssize_t n = ::write(fd, content.data() + written, content.size() - written);
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                const std::string message = std::strerror(errno);
                ::close(fd);
                throw std::runtime_error("cannot write " + tmp + ": " + message);
            }
            written += size_t(n);
        }
        ::close(fd);
        if (::rename(tmp.c_str(), path.c_str()) != 0)
            throw std::runtime_error(std::string("cannot replace ") + path + ": " + std::strerror(errno));
        if (ctx.logLine)
            ctx.logLine("Wrote SystemMaxUse=" + size + " to " + path);
    }
    checkRc(stream(ctx, {"systemctl", "restart", "systemd-journald"}), "restarting systemd-journald");
}

// ===========================================================================
// Flatpak (system installation)
// ===========================================================================

std::string flatpakUnusedAsInvokingUser(const HelperContext& ctx)
{
    requireExe("flatpak");
    std::vector<std::string> argv;
    if (ctx.invokingUid && *ctx.invokingUid != 0) {
        struct passwd pwd {};
        struct passwd* result = nullptr;
        std::vector<char> buffer(16384);
        if (::getpwuid_r(uid_t(*ctx.invokingUid), &pwd, buffer.data(), buffer.size(), &result) != 0 || !result)
            throw Refused("could not look up the user who started the app");
        argv = {requireExe("runuser"), "-u", pwd.pw_name, "--", "/usr/bin/env", "-i",
                std::string("HOME=") + pwd.pw_dir, std::string("PATH=") + kSafePath, "LC_ALL=C",
                *which("flatpak"), "uninstall", "--unused", "--system"};
    } else {
        argv = {"/usr/bin/env", "LC_ALL=C", *which("flatpak"), "uninstall", "--unused", "--system"};
    }
    const CommandResult res = ctx.runAsUser(argv);
    if (res.exitCode == 0)
        return res.out;
    std::string trimmed = res.out;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.pop_back();
    if (res.exitCode == 1 && std::regex_search(trimmed, flatpakDeclinedRe()))
        return res.out;
    throw Refused("Flatpak could not list unused runtimes: " + whyFailed(res));
}

void opFlatpakUninstall(const Value& op, HelperContext& ctx)
{
    const Value& refsValue = op["refs"];
    if (!refsValue.isArray() || refsValue.size() == 0)
        throw Refused("no runtimes given");
    std::vector<std::string> refs;
    for (const Value& value : refsValue.toArray()) {
        if (!value.isString())
            throw Refused("invalid runtime reference");
        const std::string ref = value.toString();
        if (!policy::isFlatpakRef(ref))
            throw Refused("invalid runtime reference: '" + ref + "'");
        refs.push_back(ref);
    }
    const std::vector<policy::FlatpakRow> unused = policy::parseFlatpakUnused(flatpakUnusedAsInvokingUser(ctx));
    std::vector<std::string> still;
    for (const std::string& ref : refs) {
        if (policy::flatpakRefIn(ref, unused)) {
            still.push_back(ref);
        } else if (ctx.logLine) {
            ctx.logLine("Skipping " + ref + ": Flatpak no longer reports it as unused");
        }
    }
    if (!still.empty()) {
        std::vector<std::string> argv = {"flatpak", "uninstall", "--system", "--noninteractive"};
        argv.insert(argv.end(), still.begin(), still.end());
        checkRc(stream(ctx, argv), "flatpak uninstall");
    }
}

// ===========================================================================
// Files in fixed system folders
// ===========================================================================

uint64_t safeUnlink(HelperContext& ctx, const std::string& group, const std::string& path)
{
    const auto groupIt = ctx.deleteGroups.find(group);
    if (groupIt == ctx.deleteGroups.end())
        throw Refused("unknown file group");
    const policy::DeleteGroup& info = groupIt->second;
    const std::string norm = lexicalNormalize(path);
    if (norm != path || norm.rfind(info.base + "/", 0) != 0)
        throw Refused(path + " is outside " + info.base);
    std::vector<std::string> parts = splitChar(norm.substr(info.base.size() + 1), '/');
    for (const std::string& part : parts) {
        if (part.empty() || part == "." || part == "..")
            throw Refused("bad path " + path);
    }
    if (!info.allowSubdirs && parts.size() != 1)
        throw Refused(path + " is in a sub-folder");
    if (group == "rotated-logs" && parts[0] == "journal")
        throw Refused("the journal is cleaned with journalctl, not by deleting files");
    if (!std::regex_match(parts.back(), info.nameRe))
        throw Refused(parts.back() + " does not look like a file this app may delete");

    const int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int fd = ::open(info.base.c_str(), flags);
    if (fd < 0)
        throw std::runtime_error(std::string("cannot open ") + info.base + ": " + std::strerror(errno));
    struct FdCloser
    {
        int& fd;
        ~FdCloser()
        {
            if (fd >= 0)
                ::close(fd);
        }
    } closer {fd};
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        const int next = ::openat(fd, parts[i].c_str(), flags);
        if (next < 0)
            throw std::runtime_error(std::string("cannot open ") + parts[i] + ": " + std::strerror(errno));
        ::close(fd);
        fd = next;
    }
    struct stat st {};
    if (::fstatat(fd, parts.back().c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT)
            throw FileNotFoundException(path);
        throw std::runtime_error(std::string("cannot inspect ") + path + ": " + std::strerror(errno));
    }
    if (!S_ISREG(st.st_mode))
        throw Refused(path + " is not a regular file");
    const long long now = ctx.now ? ctx.now : (long long)std::time(nullptr);
    if (group == "rotated-logs" && now - (long long)st.st_mtime < policy::kLiveLogSeconds)
        throw Refused(path + " was changed in the last hour — it may still be in use");
    if (::unlinkat(fd, parts.back().c_str(), 0) != 0) {
        if (errno == ENOENT)
            throw FileNotFoundException(path);
        throw std::runtime_error(std::string("cannot delete ") + path + ": " + std::strerror(errno));
    }
    return uint64_t(st.st_blocks) * 512;
}

void opDeleteFiles(const Value& op, HelperContext& ctx)
{
    const std::string group = op["group"].toString();
    const Value& pathsValue = op["paths"];
    if (!pathsValue.isArray() || pathsValue.size() == 0)
        throw Refused("no files given");
    const auto& paths = pathsValue.toArray();
    int failed = 0;
    for (const Value& value : paths) {
        if (!value.isString())
            throw Refused("bad path");
        const std::string path = value.toString();
        try {
            safeUnlink(ctx, group, path);
        } catch (const FileNotFoundException&) {
            continue;
        } catch (const std::exception& error) {
            ++failed;
            if (ctx.logLine)
                ctx.logLine("Skipped " + path + ": " + error.what());
        }
    }
    if (ctx.logLine)
        ctx.logLine("Deleted " + std::to_string(int(paths.size()) - failed) + " files");
    if (failed == int(paths.size()))
        throw std::runtime_error("no files could be deleted");
}

// ===========================================================================
// Request loop
// ===========================================================================

int runOperations(const Value& operations, HelperContext& ctx)
{
    int failures = 0;
    const auto& ops = operations.toArray();
    for (size_t index = 0; index < ops.size(); ++index) {
        const Value& op = ops[index];
        const std::string name = op.isObject() ? op["op"].toString() : std::string();
        emitEvent(ctx, {{"event", "start"}, {"index", int64_t(index)}, {"op", name}});
        try {
            if (!op.isObject())
                throw Refused("operation must be an object");
            if (name == "pkg-cache-clean") {
                opPkgCacheClean(op, ctx);
            } else if (name == "remove-packages") {
                opRemovePackages(op, ctx);
            } else if (name == "snap-remove-revision") {
                opSnapRemoveRevision(op, ctx);
            } else if (name == "snap-set-retain") {
                opSnapSetRetain(op, ctx);
            } else if (name == "journal-vacuum") {
                opJournalVacuum(op, ctx);
            } else if (name == "journal-set-limit") {
                opJournalSetLimit(op, ctx);
            } else if (name == "flatpak-uninstall") {
                opFlatpakUninstall(op, ctx);
            } else if (name == "delete-files") {
                opDeleteFiles(op, ctx);
            } else {
                throw Refused("unknown operation '" + name + "'");
            }
            emitEvent(ctx, {{"event", "done"}, {"index", int64_t(index)}, {"ok", true}});
        } catch (const Refused& error) {
            ++failures;
            emitEvent(ctx, {{"event", "done"},
                            {"index", int64_t(index)},
                            {"ok", false},
                            {"error", std::string("Not done, for safety: ") + error.what()}});
        } catch (const std::exception& error) {
            ++failures;
            emitEvent(ctx, {{"event", "done"},
                            {"index", int64_t(index)},
                            {"ok", false},
                            {"error", error.what()}});
        }
    }
    emitEvent(ctx, {{"event", "finished"}, {"failures", int64_t(failures)}});
    return failures;
}

int runHelperRequest(const std::string& input, HelperContext& ctx)
{
    if (ctx.euid != 0) {
        emitEvent(ctx, {{"event", "fatal"}, {"error", "The helper must be started as root (through pkexec)."}});
        return 2;
    }
    if (input.size() > policy::kMaxHelperInput) {
        emitEvent(ctx, {{"event", "fatal"}, {"error", "Request too large"}});
        return 2;
    }
    const auto request = Value::parse(input);
    if (!request || !request->isObject() || !(*request)["operations"].isArray()) {
        emitEvent(ctx, {{"event", "fatal"}, {"error", "Malformed request"}});
        return 2;
    }
    const int failures = runOperations((*request)["operations"], ctx);
    return failures == 0 ? 0 : 1;
}

} // namespace core::helper
