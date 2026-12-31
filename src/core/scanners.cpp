// SPDX-License-Identifier: MIT
#include "core/scanners.h"

#include "core/cache_info.h"
#include "core/policy.h"
#include "core/util.h"

#include "base/url.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

using cutefish::base::json::Value;

namespace core {
namespace {

constexpr uint64_t kMinListed = 1'000'000; // entries smaller than 1 MB are not listed individually
constexpr const char* kJournalConf = "/etc/systemd/journald.conf.d/60-safe-disk-cleaner.conf";

struct Entry
{
    std::string name;
    std::string path;
    bool isDir = false;
    bool isFile = false;
    bool isSymlink = false;
    uint64_t blocks = 0;
    long long mtime = 0;
};

Entry makeEntry(const std::string& dir, const std::string& name)
{
    Entry entry;
    entry.name = name;
    entry.path = joinPath(dir, name);
    struct stat st {};
    if (::lstat(entry.path.c_str(), &st) != 0)
        return entry;
    entry.isDir = S_ISDIR(st.st_mode);
    entry.isFile = S_ISREG(st.st_mode);
    entry.isSymlink = S_ISLNK(st.st_mode);
    entry.blocks = uint64_t(st.st_blocks) * 512;
    entry.mtime = st.st_mtime;
    return entry;
}

std::vector<Entry> readEntries(const std::string& dir)
{
    std::vector<Entry> entries;
    DIR* handle = ::opendir(dir.c_str());
    if (!handle)
        return entries;
    while (dirent* item = ::readdir(handle)) {
        if (std::strcmp(item->d_name, ".") == 0 || std::strcmp(item->d_name, "..") == 0)
            continue;
        Entry entry = makeEntry(dir, item->d_name);
        if (entry.path.empty())
            continue;
        struct stat st {};
        if (::lstat(entry.path.c_str(), &st) != 0)
            continue;
        entries.push_back(std::move(entry));
    }
    ::closedir(handle);
    return entries;
}

std::vector<Entry> readFiles(const std::string& dir)
{
    std::vector<Entry> files;
    for (Entry& entry : readEntries(dir)) {
        if (entry.isFile)
            files.push_back(std::move(entry));
    }
    return files;
}

bool endsWith(const std::string& text, const std::string& suffix)
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool startsWith(const std::string& text, const std::string& prefix)
{
    return text.rfind(prefix, 0) == 0;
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

std::string joinWith(const std::vector<std::string>& parts, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i)
            out += sep;
        out += parts[i];
    }
    return out;
}

std::string unameRelease()
{
    struct utsname name {};
    if (::uname(&name) != 0)
        return {};
    return name.release;
}

std::string machineArch()
{
    struct utsname name {};
    if (::uname(&name) != 0)
        return "x86_64";
    return name.machine;
}

bool isMountPoint(const std::string& path)
{
    struct stat self {};
    struct stat parent {};
    if (::lstat(path.c_str(), &self) != 0)
        return false;
    if (path == "/")
        return true;
    if (::lstat(dirName(path).c_str(), &parent) != 0)
        return false;
    return self.st_dev != parent.st_dev;
}

uint64_t blocksOfPath(const std::string& path)
{
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0)
        return 0;
    return uint64_t(st.st_blocks) * 512;
}

Action rootAction(Value op, const std::string& merge = {})
{
    Action action;
    action.kind = ActionKind::Root;
    action.op = std::move(op);
    action.merge = merge;
    return action;
}

Action userDeleteAction(const std::string& base, std::vector<std::string> paths)
{
    Action action;
    action.kind = ActionKind::UserDelete;
    action.base = base;
    action.paths = std::move(paths);
    return action;
}

// ==========================================================================
// Shared: package helpers
// ==========================================================================

std::string flatpakKind(const std::string& fid)
{
    if (endsWith(fid, ".Locale"))
        return "Translations";
    if (fid.find(".GL.") != std::string::npos || fid.find(".GL32.") != std::string::npos || endsWith(fid, ".GL"))
        return "Graphics driver for Flatpak apps";
    if (endsWith(fid, ".Debug"))
        return "Debugging symbols (for developers)";
    if (endsWith(fid, ".Sdk") || fid.find(".Sdk.") != std::string::npos)
        return "Developer kit (for building apps)";
    if (fid.find(".Codecs") != std::string::npos || [&] {
            std::string lower = fid;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return lower.find("ffmpeg") != std::string::npos;
        }())
        return "Audio/video codecs";
    if (fid.find(".Platform") != std::string::npos || fid.find(".Runtime") != std::string::npos)
        return "Shared runtime";
    return "Runtime extension";
}

std::vector<JournalFile> journalFiles()
{
    std::vector<JournalFile> files;
    std::vector<std::string> pending;
    for (const char* base : {"/var/log/journal", "/run/log/journal"})
        pending.push_back(base);
    while (!pending.empty()) {
        const std::string root = std::move(pending.back());
        pending.pop_back();
        DIR* dir = ::opendir(root.c_str());
        if (!dir)
            continue;
        std::vector<std::string> subdirs;
        while (dirent* item = ::readdir(dir)) {
            if (std::strcmp(item->d_name, ".") == 0 || std::strcmp(item->d_name, "..") == 0)
                continue;
            const std::string path = joinPath(root, item->d_name);
            struct stat st {};
            if (::lstat(path.c_str(), &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode)) {
                subdirs.push_back(path);
                continue;
            }
            if (!S_ISREG(st.st_mode))
                continue;
            const std::string name = item->d_name;
            if (!endsWith(name, ".journal") && !endsWith(name, ".journal~"))
                continue;
            JournalFile file;
            file.path = path;
            file.size = uint64_t(st.st_blocks) * 512;
            file.mtime = st.st_mtime;
            file.archived = name.find('@') != std::string::npos || endsWith(name, "~");
            files.push_back(std::move(file));
        }
        ::closedir(dir);
        for (std::string& sub : subdirs)
            pending.push_back(std::move(sub));
    }
    return files;
}

std::pair<std::string, std::string> journaldLimit()
{
    std::string ours;
    std::string effective;
    std::vector<std::string> paths = {"/usr/lib/systemd/journald.conf", "/etc/systemd/journald.conf"};
    for (const char* dirPath : {"/usr/lib/systemd/journald.conf.d", "/etc/systemd/journald.conf.d",
                                "/run/systemd/journald.conf.d"}) {
        std::vector<std::string> names;
        for (const Entry& entry : readEntries(dirPath)) {
            if (!entry.isDir && endsWith(entry.name, ".conf"))
                names.push_back(entry.name);
        }
        std::sort(names.begin(), names.end());
        for (const std::string& name : names)
            paths.push_back(joinPath(dirPath, name));
    }
    for (const std::string& path : paths) {
        const auto content = readFile(path);
        if (!content)
            continue;
        for (const std::string& raw : splitLines(*content)) {
            const std::string line = trim(raw);
            if (line.rfind("SystemMaxUse=", 0) != 0)
                continue;
            effective = trim(line.substr(13));
            if (path == kJournalConf)
                ours = effective;
        }
    }
    return {ours, effective};
}

} // namespace

// ==========================================================================
// Dates and ages
// ==========================================================================

std::string dateLabel(long long timestamp)
{
    std::time_t time = std::time_t(timestamp);
    std::tm tm {};
    localtime_r(&time, &tm);
    char buffer[64];
    std::strftime(buffer, sizeof buffer, "%d %b %Y", &tm);
    return buffer;
}

std::string ageLabel(long long timestamp)
{
    const long long now = std::time(nullptr);
    const long long days = (long long)std::floor(double(now - timestamp) / 86400.0);
    if (days <= 0)
        return "today";
    if (days == 1)
        return "yesterday";
    if (days < 60)
        return std::to_string(days) + " days ago";
    return dateLabel(timestamp);
}

// ==========================================================================
// Scan context
// ==========================================================================

ScanContext ScanContext::create()
{
    ScanContext ctx;
    ctx.home = homeDirectory();
    ctx.uid = currentUid();
    ctx.procs = runningProcessNames();
    ctx.snapsRunning = runningSnaps();
    if (which("flatpak"))
        ctx.flatpaksRunning = runningFlatpaks();
    return ctx;
}

std::vector<Category> scanAll(const ScanContext& ctx, const std::function<void(const Category&)>& onCategory,
                              const std::function<bool()>& cancelled)
{
    std::vector<Category> categories;
    categories.reserve(scanners().size());
    for (const ScannerInfo& scanner : scanners()) {
        if (cancelled && cancelled())
            break;
        Category category = runScanner(scanner, ctx);
        if (onCategory)
            onCategory(category);
        categories.push_back(std::move(category));
    }
    return categories;
}

Category runScanner(const ScannerInfo& scanner, const ScanContext& ctx)
{
    try {
        return scanner.run(ctx);
    } catch (const std::exception& error) {
        Category category;
        category.id = scanner.id;
        category.title = scanner.title;
        category.icon = scanner.icon;
        category.error = std::string("Scanning failed: ") + error.what();
        return category;
    } catch (...) {
        Category category;
        category.id = scanner.id;
        category.title = scanner.title;
        category.icon = scanner.icon;
        category.error = "Scanning failed";
        return category;
    }
}

// ==========================================================================
// 1. Old kernels
// ==========================================================================

Category scanKernels(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "kernels";
    cat.title = "Old kernels";
    cat.icon = "computer-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "The kernel is the core of Linux. A kernel update does not replace the old kernel — it installs "
        "a complete new one next to it, so you can still start the previous version from the boot menu "
        "if the new one causes problems.",
        "Every kernel update adds roughly 300–500 MB (the kernel, its drivers and headers). Old ones are only "
        "removed when someone runs “apt autoremove”, so they pile up. On computers with a separate /boot "
        "partition they can even fill it up and make updates fail.",
        "Yes, because of two rules this app always follows: it never touches the kernel you are running "
        "right now, and it always keeps at least two kernels — the newest one plus one fallback. Only "
        "versions older than those are offered.",
        "Removes all packages of the selected kernel versions with “apt-get purge”. First it asks APT for a "
        "dry run, and if APT would remove anything else than what you see here, it stops.",
        "After a kernel update, restart your computer before cleaning so the new kernel is the one in use.",
    };
    if (!which("dpkg-query") || !which("apt-get")) {
        cat.available = false;
        cat.unavailableReason =
                "Only needed on Debian/Ubuntu-based systems. Fedora keeps just the 3 newest "
                "kernels automatically, and Arch keeps only one.";
        return cat;
    }
    const CommandResult res = runCommand(
            {"dpkg-query", "-W", "-f=${db:Status-Abbrev}\t${Package}\t${Installed-Size}\n"}, 60);
    if (!res.started || res.exitCode != 0) {
        cat.error = "Could not read the list of installed packages (dpkg-query failed).";
        return cat;
    }
    std::map<std::string, std::vector<std::pair<std::string, uint64_t>>> byVersion;
    std::set<std::string> held;
    for (const std::string& line : splitLines(res.out)) {
        const std::vector<std::string> parts = splitChar(line, '\t');
        if (parts.size() != 3 || parts[0].size() < 2 || parts[0][1] != 'i')
            continue;
        const auto version = policy::kernelVersionOfPackage(parts[1]);
        if (!version)
            continue;
        if (parts[0][0] == 'h')
            held.insert(*version);
        uint64_t size = 0;
        if (!parts[2].empty()
            && std::all_of(parts[2].begin(), parts[2].end(), [](unsigned char c) { return std::isdigit(c); }))
            size = uint64_t(std::stoull(parts[2])) * 1024;
        byVersion[*version].emplace_back(parts[1], size);
    }

    const auto running = policy::runningKernelVersion(unameRelease());
    std::set<std::string> installed;
    for (const auto& [version, _] : byVersion)
        installed.insert(version);
    const policy::KernelPlan plan = policy::planKernels(installed, running, held);
    std::string newest;
    std::vector<int> newestKey;
    for (const auto& [version, _] : byVersion) {
        const std::vector<int> key = policy::kernelSortKey(version);
        if (newest.empty() || key > newestKey) {
            newest = version;
            newestKey = key;
        }
    }

    std::vector<std::string> keepSorted(plan.keep.begin(), plan.keep.end());
    std::sort(keepSorted.begin(), keepSorted.end(), [](const std::string& a, const std::string& b) {
        const std::vector<int> ka = policy::kernelSortKey(a);
        const std::vector<int> kb = policy::kernelSortKey(b);
        if (ka != kb)
            return ka > kb;
        return a > b;
    });
    std::vector<std::string> keptDesc;
    for (const std::string& version : keepSorted) {
        std::vector<std::string> why;
        if (running && version == *running)
            why.push_back("running now");
        if (version == newest)
            why.push_back("newest");
        if (held.count(version))
            why.push_back("on hold");
        if (why.empty())
            why.push_back("fallback");
        keptDesc.push_back(version + " (" + joinWith(why, ", ") + ")");
    }
    if (!keptDesc.empty()) {
        cat.info.push_back("Always kept: " + joinWith(keptDesc, "; ")
                           + ". If you deliberately keep an older "
                             "kernel as a backup, untick it below — or protect it for good with "
                             "“sudo apt-mark hold linux-image-<version>-generic”.");
    }
    if (running && !newest.empty() && *running != newest) {
        cat.warnings.push_back("A newer kernel (" + newest + ") is installed, but you are still running "
                               + *running + ". Restart the computer, then scan again — you will probably be "
                                            "able to remove one more kernel.");
    }

    std::vector<std::string> removable(plan.removable.begin(), plan.removable.end());
    std::sort(removable.begin(), removable.end(), [](const std::string& a, const std::string& b) {
        const std::vector<int> ka = policy::kernelSortKey(a);
        const std::vector<int> kb = policy::kernelSortKey(b);
        if (ka != kb)
            return ka > kb;
        return a > b;
    });
    for (const std::string& version : removable) {
        auto pkgs = byVersion[version];
        std::sort(pkgs.begin(), pkgs.end());
        std::vector<std::string> names;
        names.reserve(pkgs.size());
        uint64_t size = 0;
        for (const auto& [name, pkgSize] : pkgs) {
            names.push_back(name);
            size += pkgSize;
        }
        std::vector<Value> packageValues;
        for (const std::string& name : names)
            packageValues.push_back(name);
        Item item;
        item.id = "kernel-" + version;
        item.title = "Linux kernel " + version;
        item.subtitle = std::to_string(names.size()) + " packages: " + joinWith(std::vector<std::string>(
                names.begin(), names.begin() + std::min<size_t>(3, names.size())), ", ")
                + (names.size() > 3 ? "…" : "");
        item.size = size;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "remove-packages"},
                                                {"manager", "apt"},
                                                {"purpose", "kernels"},
                                                {"packages", Value(std::move(packageValues))}}),
                                 "packages");
        cat.items.push_back(std::move(item));
    }

    for (const FileSystem& fs : filesystems()) {
        if (fs.mountpoint == "/boot" && fs.fraction() > 0.8) {
            cat.warnings.push_back("Your /boot partition is " + std::to_string(int(fs.fraction() * 100))
                                   + "% full. Old kernels are the usual cause, and a "
                                     "full /boot makes kernel updates fail.");
        }
    }
    return cat;
}

// ==========================================================================
// 2. Package manager download cache
// ==========================================================================

Category scanPackageCache(const ScanContext& ctx)
{
    (void)ctx;
    std::string mgr, name, path, cmd;
    if (which("apt-get") && isDirectory("/var/cache/apt")) {
        mgr = "apt";
        name = "APT";
        path = "/var/cache/apt/archives";
        cmd = "apt-get clean";
    } else if (which("dnf") || which("dnf5")) {
        mgr = "dnf";
        name = "DNF";
        path = "/var/cache/dnf";
        cmd = "dnf clean packages";
    } else if (which("pacman")) {
        mgr = "pacman";
        name = "pacman";
        path = "/var/cache/pacman/pkg";
        cmd = "paccache -rk2 && paccache -ruk0";
    } else if (which("zypper")) {
        mgr = "zypper";
        name = "zypper";
        path = "/var/cache/zypp/packages";
        cmd = "zypper clean";
    }

    Category cat;
    cat.id = "package-cache";
    cat.title = "Downloaded update files";
    cat.icon = "folder-download-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "Before " + (name.empty() ? std::string("your package manager") : name)
                + " installs or updates software, it downloads the package "
                  "files and keeps a copy in "
                + (path.empty() ? std::string("its cache folder") : path) + ".",
        "Once the software is installed these copies are not needed anymore, but some update tools keep "
        "them until somebody cleans up. After months of updates this can reach hundreds of MB or more.",
        "Yes. Your installed programs never use these files. The only downside: if you reinstall the exact "
        "same version of something, it is downloaded again.",
        cmd.empty() ? "" : "Runs “" + cmd + "”.",
        "",
    };
    if (mgr.empty()) {
        cat.available = false;
        cat.unavailableReason = "No supported package manager (APT, DNF, pacman, zypper) was found.";
        return cat;
    }

    uint64_t size = 0;
    std::string sub;
    if (mgr == "apt") {
        std::vector<std::string> debs;
        uint64_t debSize = 0;
        for (const Entry& entry : readFiles("/var/cache/apt/archives")) {
            if (endsWith(entry.name, ".deb")) {
                debs.push_back(entry.path);
                debSize += entry.blocks;
            }
        }
        const uint64_t partial = diskUsage("/var/cache/apt/archives/partial");
        uint64_t bins = 0;
        for (const Entry& entry : readFiles("/var/cache/apt")) {
            if (endsWith(entry.name, ".bin"))
                bins += entry.blocks;
        }
        size = debSize + partial + bins;
        sub = std::to_string(debs.size()) + " downloaded package file" + (debs.size() == 1 ? "" : "s") + " (.deb)";
        if (bins)
            sub += " + APT's quick-lookup files (rebuilt automatically)";
        if (debs.empty() && size < kMinListed)
            size = 0;
    } else if (mgr == "dnf") {
        std::vector<std::string> rpms;
        std::vector<std::string> pending;
        for (const char* base : {"/var/cache/dnf", "/var/cache/libdnf5"})
            pending.push_back(base);
        while (!pending.empty()) {
            const std::string root = std::move(pending.back());
            pending.pop_back();
            for (const Entry& entry : readEntries(root)) {
                if (entry.isDir && !entry.isSymlink)
                    pending.push_back(entry.path);
                else if (entry.isFile && endsWith(entry.name, ".rpm"))
                    rpms.push_back(entry.path);
            }
        }
        for (const std::string& rpm : rpms)
            size += blocksOfPath(rpm);
        sub = std::to_string(rpms.size()) + " downloaded package files (.rpm)";
    } else if (mgr == "pacman") {
        if (!which("paccache")) {
            size = diskUsage(path);
            Item item;
            item.id = "pkg-cache";
            item.title = "Downloaded package files";
            item.size = size;
            item.subtitle = path;
            item.blocked = true;
            item.note = "Install “pacman-contrib” (it provides paccache) so old packages can be removed safely "
                        "while keeping the newest versions for downgrades.";
            cat.items.push_back(std::move(item));
            return cat;
        }
        for (const std::vector<std::string>& args : {std::vector<std::string> {"paccache", "-dk2"},
                                                     std::vector<std::string> {"paccache", "-duk0"}}) {
            const CommandResult res = runCommand(args, 60);
            if (!res.started)
                continue;
            for (const std::string& raw : splitLines(res.out + "\n" + res.err)) {
                const size_t pos = raw.find("disk space saved:");
                if (pos == std::string::npos)
                    continue;
                std::string value = raw.substr(pos + 17);
                while (!value.empty() && (value.front() == ' ' || value.front() == '('))
                    value.erase(value.begin());
                while (!value.empty() && (value.back() == ' ' || value.back() == ')'))
                    value.pop_back();
                if (const auto parsed = policy::parseSize(value))
                    size += *parsed;
            }
        }
        sub = "Older versions of packages (the 2 newest of each are kept for downgrades)";
    } else {
        size = diskUsage(path);
        sub = path;
    }

    if (size > 0) {
        Item item;
        item.id = "pkg-cache";
        item.title = "Downloaded package files";
        item.size = size;
        item.subtitle = sub;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "pkg-cache-clean"}, {"manager", mgr}}));
        cat.items.push_back(std::move(item));
    } else {
        cat.info.push_back("The download cache is already empty.");
    }
    return cat;
}

// ==========================================================================
// 3. Packages that are no longer needed
// ==========================================================================

namespace {

const std::set<std::string>& criticalPackages()
{
    static const std::set<std::string> packages = {
        "gnome-shell", "gdm3", "mutter", "nautilus", "ubuntu-desktop", "ubuntu-desktop-minimal", "ubuntu-session",
        "xserver-xorg-core", "xwayland", "network-manager", "networkmanager", "sudo", "systemd", "grub-pc",
        "grub-efi-amd64", "grub-efi-amd64-signed", "shim-signed", "linux-firmware", "pipewire", "wireplumber",
        "pulseaudio", "sddm", "lightdm", "plasma-desktop", "plasma-workspace", "kwin-wayland", "cinnamon",
        "xfce4-session", "bluez", "snapd", "flatpak", "apt", "dpkg", "gnome-control-center", "gnome-terminal",
        "ptyxis", "polkitd", "policykit-1", "dbus", "udisks2", "plymouth", "cups", "mesa-vulkan-drivers",
        "libgl1-mesa-dri", "xdg-desktop-portal", "xdg-desktop-portal-gnome", "gnome-session",
    };
    return packages;
}

std::string stripArch(const std::string& name)
{
    return name.substr(0, name.find(':'));
}

} // namespace

Category scanUnusedPackages(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "unused-packages";
    cat.title = "Packages no longer needed";
    cat.icon = "package-x-generic-symbolic";
    cat.risk = Risk::Caution;
    cat.needsAdmin = true;
    cat.explanation = {
        "Packages that were installed automatically because another program needed them — libraries and "
        "helpers. The program that needed them has since been removed or doesn't need them anymore.",
        "When you uninstall a program, the extra packages it pulled in stay behind until someone removes them "
        "(“apt autoremove”).",
        "Usually. Nothing you installed yourself is in this list — only things the package manager installed "
        "as dependencies and now considers orphaned. Rarely, you use one of them directly (for example a "
        "command-line tool); if you recognise something you use, leave it unchecked.",
        "Removes exactly the selected packages. On APT systems it first does a dry run and stops if APT would "
        "remove anything that is not in your selection.",
        "To keep a package that shows up here for good, mark it as installed by you: "
        "sudo apt-mark manual <package>",
    };

    struct Candidate
    {
        std::string name;
        uint64_t size = 0;
        std::string summary;
    };
    std::vector<Candidate> entries;
    std::string mgr;

    if (which("apt-get") && which("dpkg-query")) {
        mgr = "apt";
        const CommandResult res = runCommand({"apt-get", "-s", "autoremove"}, 120);
        if (!res.started) {
            cat.error = "APT could not be asked which packages are unused.";
            return cat;
        }
        const std::vector<std::string> simulated = policy::parseAptSimulation(res.out);
        std::vector<std::string> names;
        for (const std::string& name : simulated) {
            if (!policy::kernelVersionOfPackage(name))
                names.push_back(name);
        }
        if (!names.empty()) {
            std::vector<std::string> args = {"dpkg-query", "-W",
                                             "-f=${Package}:${Architecture}\t${Package}\t${Installed-Size}\t${binary:Summary}\n"};
            args.insert(args.end(), names.begin(), names.end());
            const CommandResult q = runCommand(args, 60);
            std::map<std::string, std::pair<uint64_t, std::string>> info;
            if (q.started) {
                for (const std::string& line : splitLines(q.out)) {
                    const std::vector<std::string> parts = splitChar(line, '\t');
                    if (parts.size() != 4)
                        continue;
                    uint64_t size = 0;
                    if (!parts[2].empty()
                        && std::all_of(parts[2].begin(), parts[2].end(),
                                       [](unsigned char c) { return std::isdigit(c); }))
                        size = uint64_t(std::stoull(parts[2])) * 1024;
                    info[parts[0]] = {size, parts[3]};
                    info[parts[1]] = {size, parts[3]};
                }
            }
            for (const std::string& name : names) {
                const auto it = info.find(name);
                Candidate candidate;
                candidate.name = name;
                if (it != info.end()) {
                    candidate.size = it->second.first;
                    candidate.summary = it->second.second;
                }
                entries.push_back(std::move(candidate));
            }
        }
        bool kernelsAlso = false;
        for (const std::string& name : simulated) {
            if (policy::kernelVersionOfPackage(name))
                kernelsAlso = true;
        }
        if (kernelsAlso) {
            cat.info.push_back("Old kernels that APT would also remove are listed under “Old kernels” instead.");
        }
    } else if (which("dnf") || which("dnf5")) {
        mgr = "dnf";
        const CommandResult res = runCommand(
                {"dnf", "repoquery", "--unneeded", "--installed", "--queryformat", "%{name}\n"}, 180);
        std::set<std::string> names;
        if (res.started) {
            for (const std::string& raw : splitLines(res.out)) {
                const std::string name = trim(raw);
                if (!name.empty() && policy::isGenericPackage(name))
                    names.insert(name);
            }
        }
        if (!names.empty()) {
            std::vector<std::string> args = {"rpm", "-q", "--qf", "%{NAME}\t%{SIZE}\t%{SUMMARY}\n"};
            args.insert(args.end(), names.begin(), names.end());
            const CommandResult q = runCommand(args, 60);
            if (q.started) {
                for (const std::string& line : splitLines(q.out)) {
                    const std::vector<std::string> parts = splitChar(line, '\t');
                    if (parts.size() != 3)
                        continue;
                    Candidate candidate;
                    candidate.name = parts[0];
                    if (!parts[1].empty()
                        && std::all_of(parts[1].begin(), parts[1].end(),
                                       [](unsigned char c) { return std::isdigit(c); }))
                        candidate.size = std::stoull(parts[1]);
                    candidate.summary = parts[2];
                    entries.push_back(std::move(candidate));
                }
            }
        }
    } else if (which("pacman")) {
        mgr = "pacman";
        const CommandResult res = runCommand({"pacman", "-Qdtq"}, 60);
        std::vector<std::string> names;
        if (res.started) {
            for (const std::string& raw : splitLines(res.out)) {
                const std::string name = trim(raw);
                if (!name.empty())
                    names.push_back(name);
            }
        }
        if (!names.empty()) {
            std::vector<std::string> args = {"pacman", "-Qi"};
            args.insert(args.end(), names.begin(), names.end());
            const CommandResult q = runCommand(args, 60);
            std::map<std::string, std::string> cur;
            if (q.started) {
                std::vector<std::string> lines = splitLines(q.out);
                lines.push_back("");
                for (const std::string& line : lines) {
                    if (trim(line).empty()) {
                        if (cur.count("Name")) {
                            Candidate candidate;
                            candidate.name = cur["Name"];
                            candidate.size = policy::parseSize(cur["Installed Size"]).value_or(0);
                            candidate.summary = cur["Description"];
                            entries.push_back(std::move(candidate));
                        }
                        cur.clear();
                    } else {
                        const size_t pos = line.find(" : ");
                        if (pos != std::string::npos)
                            cur[trim(line.substr(0, pos))] = trim(line.substr(pos + 3));
                    }
                }
            }
        }
    } else {
        cat.available = false;
        cat.unavailableReason = "No supported package manager (APT, DNF, pacman) was found.";
        return cat;
    }

    std::vector<std::string> critical;
    for (const Candidate& candidate : entries) {
        if (criticalPackages().count(stripArch(candidate.name)))
            critical.push_back(candidate.name);
    }
    const bool unusual = !critical.empty() || entries.size() > 60;
    if (unusual) {
        cat.risk = Risk::Review;
        std::string shown;
        if (!critical.empty()) {
            shown = joinWith(std::vector<std::string>(critical.begin(),
                                                      critical.begin() + std::min<size_t>(5, critical.size())),
                             ", ");
        } else {
            shown = std::to_string(entries.size()) + " packages";
        }
        cat.warnings.push_back("This list looks unusual (" + shown
                               + "). That normally happens after a “meta-package” such as "
                                 "ubuntu-desktop was removed: the package manager then thinks everything it "
                                 "brought in is no longer needed. Do NOT clean this unless you know why it "
                                 "happened. To keep packages, run: sudo apt-mark manual <package>");
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const Candidate& a, const Candidate& b) { return a.size > b.size; });
    for (const Candidate& candidate : entries) {
        const bool isCritical = criticalPackages().count(stripArch(candidate.name)) > 0;
        Item item;
        item.id = "pkg-" + candidate.name;
        item.title = candidate.name;
        item.subtitle = candidate.summary.empty() ? "No description" : candidate.summary;
        item.size = candidate.size;
        item.risk = (isCritical || unusual) ? Risk::Review : Risk::Caution;
        item.selectedByDefault = false;
        item.note = isCritical ? "Important system package — keep it unless you are sure." : "";
        item.action = rootAction(Value::object({{"op", "remove-packages"},
                                                {"manager", mgr},
                                                {"purpose", "autoremove"},
                                                {"packages", Value(Value::Array{candidate.name})}}),
                                 "packages");
        cat.items.push_back(std::move(item));
    }
    if (entries.empty())
        cat.info.push_back("No orphaned packages — nothing to remove.");
    return cat;
}

// ==========================================================================
// 4. Old Snap versions
// ==========================================================================

Category scanSnaps(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "snaps";
    cat.title = "Old Snap versions";
    cat.icon = "software-update-available-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "Snap apps (on Ubuntu for example Firefox, Thunderbird and the Snap Store) are stored as compressed "
        "images. When a snap updates, the previous version is kept on disk — disabled — so you can go back "
        "with “snap revert” if the update breaks something.",
        "snapd keeps 2 versions of every snap by default (3 on some systems). Big snaps such as GNOME "
        "platform runtimes, browsers or Steam waste hundreds of MB per old version.",
        "Yes. Only DISABLED versions are listed — they are not running and not used by anything. You only "
        "lose the option to roll back to that exact version (together with that old version's data snapshot).",
        "Runs “snap remove <name> --revision=<number>” for each selected old version.",
        "Below you can choose how many versions snapd keeps from now on. 2 is the lowest value snapd allows "
        "(the current one plus one to roll back to).",
    };
    if (!which("snap")) {
        cat.available = false;
        cat.unavailableReason = "Snap is not installed on this system.";
        return cat;
    }
    const CommandResult res = runCommand({"snap", "list", "--all"}, 60);
    if (res.started && res.exitCode != 0 && res.err.find("No snaps") != std::string::npos) {
        cat.info.push_back("No snaps are installed.");
        return cat;
    }
    if (!res.started || res.exitCode != 0) {
        cat.error = "Could not talk to snapd (is the snapd service running?).";
        return cat;
    }
    for (const policy::SnapRow& row : policy::parseSnapListAll(res.out)) {
        const std::vector<std::string> notes = splitChar(row.notes, ',');
        if (std::find(notes.begin(), notes.end(), "disabled") == notes.end())
            continue;
        if (!policy::isSnapName(row.name) || !policy::isSnapRevision(row.rev))
            continue;
        const std::string path = "/var/lib/snapd/snaps/" + row.name + "_" + row.rev + ".snap";
        uint64_t size = blocksOfPath(path);
        if (!size) {
            struct stat st {};
            if (::lstat(path.c_str(), &st) == 0)
                size = uint64_t(st.st_size);
        }
        Item item;
        item.id = "snap-" + row.name + "-" + row.rev;
        item.title = row.name + " — old version " + row.version;
        item.subtitle = "Revision " + row.rev + " · disabled, only kept so you could roll back";
        item.size = size;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "snap-remove-revision"},
                                                {"name", row.name},
                                                {"revision", row.rev}}));
        cat.items.push_back(std::move(item));
    }
    std::stable_sort(cat.items.begin(), cat.items.end(),
                     [](const Item& a, const Item& b) { return a.size > b.size; });
    if (cat.items.empty())
        cat.info.push_back("No old snap versions are stored.");

    std::string current;
    const CommandResult got = runCommand({"snap", "get", "system", "refresh.retain"}, 20);
    if (got.started && got.exitCode == 0)
        current = trim(got.out);
    Setting setting;
    setting.id = "snap-retain";
    setting.title = "Versions snapd keeps of each snap";
    setting.subtitle = "Currently: "
            + (current.empty() ? std::string("system default (2 on desktops, 3 on Ubuntu Core)") : current);
    setting.choices = {{"2 — current + 1 to roll back (smallest)", "2"}, {"3 versions", "3"}};
    setting.current = current;
    setting.op = "snap-set-retain";
    setting.param = "value";
    cat.settings.push_back(std::move(setting));
    return cat;
}

// ==========================================================================
// 5. Unused Flatpak runtimes
// ==========================================================================

namespace {

struct FlatpakFound
{
    std::string installation;
    std::string ref;
    std::string id;
    std::string branch;
    uint64_t size = 0;
};

std::vector<FlatpakFound> flatpakUnusedCli()
{
    std::vector<FlatpakFound> out;
    for (const char* kind : {"system", "user"}) {
        const CommandResult res = runCommand({"flatpak", "uninstall", "--unused", std::string("--") + kind}, 60);
        if (!res.started)
            continue;
        const std::vector<policy::FlatpakRow> rows = policy::parseFlatpakUnused(res.out);
        if (rows.empty())
            continue;
        std::map<std::pair<std::string, std::string>, std::pair<std::string, uint64_t>> sizes;
        const CommandResult listing = runCommand(
                {"flatpak", "list", "--all", std::string("--") + kind, "--columns=ref,size"}, 60);
        if (listing.started) {
            for (const std::string& line : splitLines(listing.out)) {
                const std::vector<std::string> cells = splitChar(line, '\t');
                if (cells.size() < 2)
                    continue;
                std::vector<std::string> refParts = splitChar(cells[0], '/');
                if (refParts.size() != 3)
                    continue;
                sizes[{refParts[0], refParts[2]}] = {refParts[1], policy::parseSize(cells[1]).value_or(0)};
            }
        }
        for (const policy::FlatpakRow& row : rows) {
            std::string arch;
            uint64_t size = 0;
            const auto it = sizes.find({row.id, row.branch});
            if (it != sizes.end()) {
                arch = it->second.first;
                size = it->second.second;
            }
            if (row.arch)
                arch = *row.arch;
            if (arch.empty())
                arch = machineArch();
            FlatpakFound found;
            found.installation = kind;
            found.ref = "runtime/" + row.id + "/" + arch + "/" + row.branch;
            found.id = row.id;
            found.branch = row.branch;
            found.size = size;
            out.push_back(std::move(found));
        }
    }
    return out;
}

} // namespace

Category scanFlatpak(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "flatpak";
    cat.title = "Unused Flatpak runtimes";
    cat.icon = "application-x-addon-symbolic";
    cat.risk = Risk::Safe;
    cat.explanation = {
        "Flatpak apps don't use your system's libraries. They run on shared “runtimes” (for example GNOME 48, "
        "KDE 6 or Freedesktop 24.08), plus extras such as translations and graphics drivers. When your apps "
        "move to a newer runtime, the old one is left behind.",
        "Runtimes are big — often 300 MB to 1 GB each — and Flatpak doesn't remove the old ones by itself.",
        "Yes. The list comes from Flatpak itself (the same check as “flatpak uninstall --unused”): only "
        "runtimes and extensions that no installed app needs. Pinned runtimes are never included. Sizes are "
        "Flatpak's own numbers; because Flatpak shares identical files between runtimes, the space actually "
        "freed can be a little smaller.",
        "Runs “flatpak uninstall --noninteractive <runtime>” for each selected runtime. System-wide runtimes "
        "need your password, your personal ones don't. Before removing, the list is checked again.",
        "",
    };
    if (!which("flatpak")) {
        cat.available = false;
        cat.unavailableReason = "Flatpak is not installed on this system.";
        return cat;
    }
    std::vector<FlatpakFound> found = flatpakUnusedCli();
    std::stable_sort(found.begin(), found.end(),
                     [](const FlatpakFound& a, const FlatpakFound& b) { return a.size > b.size; });
    for (const FlatpakFound& f : found) {
        if (!policy::isFlatpakRef(f.ref))
            continue;
        const std::string where = f.installation == "system" ? "system-wide" : "your user only";
        Action action;
        if (f.installation == "system") {
            cat.needsAdmin = true;
            action = rootAction(Value::object({{"op", "flatpak-uninstall"},
                                               {"refs", Value(Value::Array{f.ref})}}),
                                "refs");
        } else {
            action.kind = ActionKind::FlatpakUser;
            action.refs = {f.ref};
        }
        Item item;
        item.id = "flatpak-" + f.installation + "-" + f.ref;
        item.title = f.id + " (" + f.branch + ")";
        item.subtitle = flatpakKind(f.id) + " · installed " + where;
        item.size = f.size;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = std::move(action);
        cat.items.push_back(std::move(item));
    }
    if (cat.items.empty())
        cat.info.push_back("Every installed Flatpak runtime is used by an app.");
    return cat;
}

// ==========================================================================
// 6. System journal
// ==========================================================================

uint64_t journalVacuumEstimate(const std::vector<JournalFile>& files, uint64_t target)
{
    uint64_t total = 0;
    for (const JournalFile& file : files)
        total += file.size;
    uint64_t freed = 0;
    std::vector<const JournalFile*> ordered;
    for (const JournalFile& file : files)
        ordered.push_back(&file);
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const JournalFile* a, const JournalFile* b) { return a->mtime < b->mtime; });
    for (const JournalFile* file : ordered) {
        if (total <= target)
            break;
        if (file->archived) {
            total -= file->size;
            freed += file->size;
        }
    }
    return freed;
}

Category scanJournal(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "journal";
    cat.title = "System journal (logs)";
    cat.icon = "text-x-generic-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "The systemd journal is the system log: messages from the kernel, services and apps — the thing you "
        "read with “journalctl” when troubleshooting crashes or errors.",
        "By default the journal may use up to 10% of the disk (at most 4 GB) and keeps months of history. "
        "A service that logs errors over and over can fill it quickly.",
        "Yes. Only the OLDEST archived log files are deleted until the journal is down to the size you "
        "pick. Recent logs — including everything from the current boot — are always kept. If you are "
        "investigating a problem from weeks ago, choose a bigger size or wait.",
        "Runs “journalctl --vacuum-size=<size>”.",
        "Set a permanent size limit below, so the journal never grows this big again.",
    };
    if (!isSystemd() || !which("journalctl")) {
        cat.available = false;
        cat.unavailableReason = "This system does not run systemd-journald.";
        return cat;
    }
    const std::vector<JournalFile> files = journalFiles();
    uint64_t total = 0;
    size_t archivedCount = 0;
    long long oldest = 0;
    for (const JournalFile& file : files) {
        total += file.size;
        if (file.archived)
            ++archivedCount;
        if (!oldest || file.mtime < oldest)
            oldest = file.mtime;
    }
    if (oldest)
        cat.info.push_back("The journal uses " + humanSize(total) + " and goes back to " + dateLabel(oldest) + ".");

    std::vector<Choice> choices;
    for (const std::string& value : policy::kJournalVacuumSizes) {
        const uint64_t target = policy::parseSize(value).value_or(0);
        Choice choice;
        choice.label = "Keep the newest " + humanSize(target);
        choice.value = value;
        choice.size = journalVacuumEstimate(files, target);
        choices.push_back(std::move(choice));
    }
    constexpr int defaultChoice = 2; // 500M: gentle default, keeps a good amount of history
    bool anyChoice = false;
    for (const Choice& choice : choices) {
        if (choice.size)
            anyChoice = true;
    }
    if (anyChoice) {
        Item item;
        item.id = "journal-vacuum";
        item.title = "Old entries in the system journal";
        item.subtitle = std::to_string(archivedCount) + " archived log files; the newest logs are always kept";
        item.size = choices[defaultChoice].size;
        item.risk = Risk::Safe;
        item.selectedByDefault = choices[defaultChoice].size > 0;
        item.choices = choices;
        item.defaultChoice = defaultChoice;
        item.action = rootAction(Value::object({{"op", "journal-vacuum"}, {"size", choices[defaultChoice].value}}));
        cat.items.push_back(std::move(item));
    } else {
        cat.info.push_back("The journal is already small.");
    }

    const auto [ours, effective] = journaldLimit();
    const std::string current = !ours.empty() ? ours : (effective.empty() ? "default" : "");
    Setting setting;
    setting.id = "journal-limit";
    setting.title = "Maximum journal size";
    setting.subtitle = effective.empty()
            ? "Currently: system default (10% of the disk, at most 4 GB)"
            : "Currently: " + effective + (ours.empty() ? " (set by your system configuration)" : "");
    setting.choices = {{"200 MB", "200M"}, {"500 MB (recommended)", "500M"}, {"1 GB", "1G"}, {"2 GB", "2G"},
                       {"System default", "default"}};
    setting.current = current;
    setting.op = "journal-set-limit";
    setting.param = "size";
    cat.settings.push_back(std::move(setting));
    return cat;
}

// ==========================================================================
// 7. Crash reports and core dumps
// ==========================================================================

Category scanCrashes(const ScanContext& ctx)
{
    (void)ctx;
    Category cat;
    cat.id = "crashes";
    cat.title = "Crash reports & core dumps";
    cat.icon = "dialog-warning-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "When a program crashes, Linux saves a snapshot of its memory (a “core dump”), and Ubuntu's crash "
        "reporter Apport writes a crash report. Developers and crash-report tools use them to find out why "
        "the crash happened.",
        "Each crash can leave tens or hundreds of MB, and they are cleaned up only slowly (or never). A program "
        "that keeps crashing can fill the disk.",
        "Yes. They are only useful for diagnosing a crash. If you are trying to fix a crash right now, look at "
        "the newest ones first (for example with “coredumpctl list” or a crash report viewer), then clean.",
        "Deletes the selected files from /var/crash and /var/lib/systemd/coredump. They belong to the system, "
        "so your password is needed.",
        "",
    };
    std::map<std::string, std::vector<Entry>> groups;
    for (const Entry& entry : readFiles("/var/crash")) {
        if (!policy::isApportCrashName(entry.name))
            continue;
        const size_t dot = entry.name.rfind('.');
        const std::string stem = entry.name.substr(0, dot);
        groups[stem].push_back(entry);
    }
    for (const auto& [stem, entries] : groups) {
        std::string prog = stem;
        const size_t dot = stem.rfind('.');
        if (dot != std::string::npos) {
            prog = stem.substr(0, dot);
            std::replace(prog.begin(), prog.end(), '_', '/');
        }
        long long mtime = 0;
        uint64_t size = 0;
        std::vector<std::string> paths;
        for (const Entry& entry : entries) {
            mtime = std::max(mtime, entry.mtime);
            size += entry.blocks;
            paths.push_back(entry.path);
        }
        std::vector<Value> pathValues;
        for (const std::string& path : paths)
            pathValues.push_back(path);
        Item item;
        item.id = "crash-" + stem;
        const std::string base = baseName(prog);
        item.title = base.empty() ? stem : base;
        item.subtitle = "Crash report for " + prog + " · " + ageLabel(mtime);
        item.size = size;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "delete-files"},
                                                {"group", "crash"},
                                                {"paths", Value(std::move(pathValues))}}),
                                 "paths");
        cat.items.push_back(std::move(item));
    }
    for (const Entry& entry : readFiles("/var/lib/systemd/coredump")) {
        if (!policy::isCoredumpName(entry.name))
            continue;
        const std::vector<std::string> parts = splitChar(entry.name, '.');
        std::string comm = entry.name;
        if (parts.size() > 1) {
            comm = parts[1];
            const std::string needle = "\\x2d";
            size_t pos = 0;
            while ((pos = comm.find(needle, pos)) != std::string::npos) {
                comm.replace(pos, needle.size(), "-");
                pos += 1;
            }
        }
        Item item;
        item.id = "core-" + entry.name;
        item.title = comm;
        item.subtitle = "Core dump (memory snapshot) · " + ageLabel(entry.mtime);
        item.size = entry.blocks;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "delete-files"},
                                                {"group", "coredump"},
                                                {"paths", Value(Value::Array{entry.path})}}),
                                 "paths");
        cat.items.push_back(std::move(item));
    }
    std::stable_sort(cat.items.begin(), cat.items.end(),
                     [](const Item& a, const Item& b) { return a.size > b.size; });
    if (cat.items.empty())
        cat.info.push_back("No crash reports or core dumps are stored.");
    return cat;
}

// ==========================================================================
// 8. Old rotated log files
// ==========================================================================

Category scanRotatedLogs(const ScanContext& ctx)
{
    (void)ctx;
    const long long now = std::time(nullptr);
    Category cat;
    cat.id = "rotated-logs";
    cat.title = "Old log files";
    cat.icon = "document-open-recent-symbolic";
    cat.risk = Risk::Safe;
    cat.needsAdmin = true;
    cat.explanation = {
        "Classic text logs in /var/log (syslog, kern.log, auth.log, dpkg.log …). Every week or so a tool "
        "called logrotate renames the current log to “.1” and compresses older ones (“.2.gz”, “.3.gz” …).",
        "Old copies are kept for several weeks. Usually small, but a noisy program can create big ones.",
        "Yes. Only old, rotated copies are deleted. The current log files that are still being written to are "
        "never touched.",
        "Deletes old copies such as syslog.1, kern.log.2.gz or messages-20261001 from /var/log.",
        "",
    };
    std::vector<std::string> paths;
    uint64_t size = 0;
    int unreadable = 0;
    std::vector<std::string> pending {"/var/log"};
    while (!pending.empty()) {
        const std::string root = std::move(pending.back());
        pending.pop_back();
        DIR* dir = ::opendir(root.c_str());
        if (!dir)
            continue;
        std::vector<std::string> subdirs;
        std::vector<Entry> files;
        while (dirent* item = ::readdir(dir)) {
            if (std::strcmp(item->d_name, ".") == 0 || std::strcmp(item->d_name, "..") == 0)
                continue;
            const std::string name = item->d_name;
            const std::string path = joinPath(root, name);
            struct stat st {};
            if (::lstat(path.c_str(), &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode)) {
                if (root == "/var/log" && name == "journal")
                    continue;
                subdirs.push_back(path);
            } else if (S_ISREG(st.st_mode)) {
                Entry entry;
                entry.name = name;
                entry.path = path;
                entry.isFile = true;
                entry.blocks = uint64_t(st.st_blocks) * 512;
                entry.mtime = st.st_mtime;
                files.push_back(std::move(entry));
            }
        }
        ::closedir(dir);
        for (const std::string& sub : subdirs) {
            if (::access(sub.c_str(), R_OK | X_OK) != 0) {
                ++unreadable;
                continue;
            }
            pending.push_back(sub);
        }
        for (const Entry& entry : files) {
            if (!policy::isRotatedLogName(entry.name))
                continue;
            if (now - entry.mtime > policy::kLiveLogSeconds) {
                paths.push_back(entry.path);
                size += entry.blocks;
            }
        }
    }
    std::sort(paths.begin(), paths.end());
    if (!paths.empty()) {
        std::vector<Value> pathValues;
        for (const std::string& path : paths)
            pathValues.push_back(path);
        Item item;
        item.id = "rotated-logs";
        item.title = "Old, rotated log files";
        item.subtitle = std::to_string(paths.size()) + " file" + (paths.size() == 1 ? "" : "s") + " in /var/log";
        item.size = size;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = rootAction(Value::object({{"op", "delete-files"},
                                                {"group", "rotated-logs"},
                                                {"paths", Value(std::move(pathValues))}}),
                                 "paths");
        cat.items.push_back(std::move(item));
    } else {
        cat.info.push_back("No old log copies were found.");
    }
    if (unreadable) {
        cat.sizeIsEstimate = true;
        cat.info.push_back(std::to_string(unreadable)
                           + " log folders can only be read by the administrator, so a few files may "
                             "not be counted.");
    }
    return cat;
}

// ==========================================================================
// 9. Thumbnails
// ==========================================================================

std::optional<std::string> pngThumbUri(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return std::nullopt;
    unsigned char signature[8];
    file.read(reinterpret_cast<char*>(signature), 8);
    if (file.gcount() != 8 || std::memcmp(signature, "\x89PNG\r\n\x1a\n", 8) != 0)
        return std::nullopt;
    auto readU32 = [&file](uint32_t& value) {
        unsigned char bytes[4];
        file.read(reinterpret_cast<char*>(bytes), 4);
        if (file.gcount() != 4)
            return false;
        value = (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) | (uint32_t(bytes[2]) << 8)
                | uint32_t(bytes[3]);
        return true;
    };
    for (int i = 0; i < 64; ++i) {
        uint32_t length = 0;
        if (!readU32(length))
            return std::nullopt;
        char type[4];
        file.read(type, 4);
        if (file.gcount() != 4)
            return std::nullopt;
        if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0)
            return std::nullopt;
        const bool isText = std::memcmp(type, "tEXt", 4) == 0;
        const bool isITxt = std::memcmp(type, "iTXt", 4) == 0;
        if ((isText || isITxt) && length < 65536) {
            std::string data(length, '\0');
            file.read(data.data(), std::streamsize(length));
            if (size_t(file.gcount()) != length)
                return std::nullopt;
            const size_t zero = data.find('\0');
            if (zero != std::string::npos && data.substr(0, zero) == "Thumb::URI") {
                std::string value = data.substr(zero + 1);
                if (isITxt) {
                    if (value.size() < 2)
                        return std::nullopt;
                    value = value.substr(2);
                    const size_t first = value.find('\0');
                    if (first == std::string::npos)
                        return std::nullopt;
                    const size_t second = value.find('\0', first + 1);
                    if (second == std::string::npos)
                        return std::nullopt;
                    value = value.substr(second + 1);
                }
                return value;
            }
            file.seekg(4, std::ios::cur);
        } else {
            file.seekg(std::streamoff(length) + 4, std::ios::cur);
        }
        if (!file)
            return std::nullopt;
    }
    return std::nullopt;
}

std::optional<std::string> removableRoot(const std::string& path)
{
    const std::vector<std::string> parts = splitChar(path, '/');
    // parts[0] is empty for an absolute path.
    if (startsWith(path, "/media/") && parts.size() > 3)
        return "/" + parts[1] + "/" + parts[2] + "/" + parts[3];
    if (startsWith(path, "/run/media/") && parts.size() > 4)
        return "/" + parts[1] + "/" + parts[2] + "/" + parts[3] + "/" + parts[4];
    if (startsWith(path, "/mnt/") && parts.size() > 2)
        return "/" + parts[1] + "/" + parts[2];
    return std::nullopt;
}

ThumbnailState thumbnailStatus(const std::optional<std::string>& uri)
{
    if (!uri || !startsWith(*uri, "file://"))
        return ThumbnailState::Kept;
    const std::string rest = uri->substr(7);
    const size_t query = rest.find_first_of("?#");
    std::string path = rest.substr(0, query);
    // urlparse("file://host/path").path ignores a host; file:///path keeps the path.
    if (!path.empty() && path[0] != '/') {
        const size_t slash = path.find('/');
        path = slash == std::string::npos ? std::string() : path.substr(slash);
    }
    path = cutefish::base::url::percentDecoded(path);
    if (lexists(path))
        return ThumbnailState::Kept;
    if (const auto root = removableRoot(path)) {
        if (!isMountPoint(*root))
            return ThumbnailState::Offline;
    }
    return ThumbnailState::Orphan;
}

Category scanThumbnails(const ScanContext& ctx)
{
    Category cat;
    cat.id = "thumbnails";
    cat.title = "Picture previews";
    cat.icon = "image-x-generic-symbolic";
    cat.risk = Risk::Safe;
    cat.explanation = {
        "Small preview pictures that your file manager and image viewers create for photos, videos and "
        "documents, so folders can show previews instantly. They live in ~/.cache/thumbnails.",
        "Previews are never cleaned up automatically — not even when you delete the original file. After years "
        "of photos, downloads and USB sticks, this folder can grow to several GB.",
        "Yes. This app reads every preview to find out which file it belongs to, so it can delete only the "
        "previews of files that no longer exist and keep the useful ones. Previews of files on USB drives that "
        "aren't plugged in right now are kept.",
        "Deletes the selected preview images from ~/.cache/thumbnails. No password needed.",
        "",
    };
    const std::string base = joinPath(ctx.home, ".cache/thumbnails");
    std::vector<std::string> orphanPaths;
    uint64_t orphanSize = 0;
    std::vector<std::string> otherPaths;
    std::set<std::string> otherSeen;
    uint64_t otherSize = 0;
    int offline = 0;

    std::vector<Entry> subs;
    for (Entry& entry : readEntries(base)) {
        if (entry.isDir && !entry.isSymlink)
            subs.push_back(std::move(entry));
    }
    for (const Entry& sub : subs) {
        for (const Entry& entry : readFiles(sub.path)) {
            const uint64_t size = entry.blocks;
            if (sub.name == "fail" || !endsWith(entry.name, ".png")) {
                otherPaths.push_back(entry.path);
                otherSeen.insert(entry.path);
                otherSize += size;
                continue;
            }
            const ThumbnailState status = thumbnailStatus(pngThumbUri(entry.path));
            if (status == ThumbnailState::Orphan) {
                orphanPaths.push_back(entry.path);
                orphanSize += size;
            } else {
                if (status == ThumbnailState::Offline)
                    ++offline;
                otherPaths.push_back(entry.path);
                otherSeen.insert(entry.path);
                otherSize += size;
            }
        }
        if (sub.name == "fail") {
            std::vector<std::string> pending {sub.path};
            while (!pending.empty()) {
                const std::string root = std::move(pending.back());
                pending.pop_back();
                for (const Entry& entry : readEntries(root)) {
                    if (entry.isDir && !entry.isSymlink) {
                        pending.push_back(entry.path);
                    } else if (entry.isFile && !otherSeen.count(entry.path)) {
                        otherPaths.push_back(entry.path);
                        otherSeen.insert(entry.path);
                        otherSize += entry.blocks;
                    }
                }
            }
        }
    }
    std::sort(orphanPaths.begin(), orphanPaths.end());
    std::sort(otherPaths.begin(), otherPaths.end());
    if (!orphanPaths.empty()) {
        Item item;
        item.id = "thumbs-orphan";
        item.title = "Previews of files that no longer exist";
        item.subtitle = std::to_string(orphanPaths.size())
                + " previews of deleted or moved files — useless now";
        item.size = orphanSize;
        item.risk = Risk::Safe;
        item.selectedByDefault = true;
        item.action = userDeleteAction(base, orphanPaths);
        cat.items.push_back(std::move(item));
    }
    if (!otherPaths.empty()) {
        Item item;
        item.id = "thumbs-other";
        item.title = "All other previews";
        item.subtitle = std::to_string(otherPaths.size())
                + " previews of files you still have. Your file manager recreates them "
                  "as you browse — photo folders will be slow to show previews at first";
        item.size = otherSize;
        item.risk = Risk::Caution;
        item.selectedByDefault = false;
        item.action = userDeleteAction(base, otherPaths);
        cat.items.push_back(std::move(item));
    }
    if (offline) {
        cat.info.push_back(std::to_string(offline)
                           + " previews belong to drives that aren't plugged in; they are kept as “other "
                             "previews”.");
    }
    if (cat.items.empty())
        cat.info.push_back("There are no stored previews.");
    return cat;
}

// ==========================================================================
// 10. User cache (~/.cache)
// ==========================================================================

Category scanUserCache(const ScanContext& ctx)
{
    Category cat;
    cat.id = "user-cache";
    cat.title = "App caches in your home";
    cat.icon = "folder-symbolic";
    cat.risk = Risk::Caution;
    cat.explanation = {
        "~/.cache is the folder where programs keep temporary data they can rebuild: downloads, compiled "
        "shaders, web caches, search indexes. Your documents, photos and settings are never stored here.",
        "Programs may fill it freely, and many never clean up after themselves. Programs you uninstalled often "
        "leave their cache behind forever.",
        "Usually. Every folder is explained below and has its own risk label. In the worst case a program is "
        "slower the first time or downloads something again. Programs that are running right now are locked, "
        "so you can't break them while they're in use.",
        "Deletes the selected folders inside ~/.cache. No password needed.",
        "",
    };
    const std::string base = joinPath(ctx.home, ".cache");
    for (const Entry& entry : readEntries(base)) {
        if (skipInUserCache().count(entry.name) || entry.isSymlink)
            continue;
        const uint64_t size = diskUsage(entry.path);
        if (size < kMinListed) {
            ++cat.hiddenSmall;
            continue;
        }
        const auto it = knownCaches().find(entry.name);
        std::string label;
        std::string desc;
        Risk risk = Risk::Caution;
        std::vector<std::string> processes;
        if (it != knownCaches().end()) {
            label = it->second.label;
            desc = it->second.description;
            risk = it->second.risk;
            processes = it->second.processes;
        } else {
            label = entry.name;
            desc = unknownCacheDescription(entry.name);
            risk = Risk::Caution;
            processes = {[&] {
                std::string lower = entry.name;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                               [](unsigned char c) { return char(std::tolower(c)); });
                return lower;
            }()};
        }
        std::string running;
        for (const std::string& process : processes) {
            std::string lower = process;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return char(std::tolower(c)); });
            if (ctx.procs.count(lower)) {
                running = process;
                break;
            }
        }
        Item item;
        item.id = "cache-" + entry.name;
        item.title = label;
        item.subtitle = "~/.cache/" + entry.name + " — " + desc;
        item.size = size;
        item.risk = risk;
        item.selectedByDefault = risk == Risk::Safe && running.empty();
        item.action = userDeleteAction(base, {entry.path});
        if (!running.empty()) {
            item.blocked = true;
            item.note = "“" + running + "” is running — close it, then scan again.";
        }
        cat.items.push_back(std::move(item));
    }
    std::stable_sort(cat.items.begin(), cat.items.end(),
                     [](const Item& a, const Item& b) { return a.size > b.size; });
    if (cat.hiddenSmall) {
        cat.info.push_back(std::to_string(cat.hiddenSmall) + " small folders (under 1 MB each) are not listed.");
    }
    return cat;
}

// ==========================================================================
// 11. Flatpak / Snap app caches
// ==========================================================================

Category scanAppCaches(const ScanContext& ctx)
{
    Category cat;
    cat.id = "app-caches";
    cat.title = "Flatpak & Snap app caches";
    cat.icon = "application-x-executable-symbolic";
    cat.risk = Risk::Caution;
    cat.explanation = {
        "Apps installed as Flatpak or Snap are sandboxed, so they keep their own private cache instead of "
        "using ~/.cache — Flatpak apps in ~/.var/app/<app>/cache, Snap apps in ~/snap/<app>/common/.cache.",
        "Just like normal caches, nothing cleans them up automatically.",
        "Usually. Same as other caches: the app may be a bit slower the first time afterwards. Your settings and "
        "files of these apps are stored elsewhere and are not touched. Running apps are locked.",
        "Deletes the cache folder of each selected app. No password needed.",
        "",
    };
    const std::string varApp = joinPath(ctx.home, ".var/app");
    std::vector<std::string> flatpakApps;
    for (const Entry& entry : readEntries(varApp)) {
        if (entry.isDir && !entry.isSymlink)
            flatpakApps.push_back(entry.name);
    }
    std::sort(flatpakApps.begin(), flatpakApps.end());
    for (const std::string& app : flatpakApps) {
        const std::string base = joinPath(varApp, app);
        const std::string path = joinPath(base, "cache");
        if (!isDirectory(path) || isSymlink(path))
            continue;
        const uint64_t size = diskUsage(path);
        if (size < kMinListed) {
            ++cat.hiddenSmall;
            continue;
        }
        const std::string shortName = app.substr(app.rfind('.') == std::string::npos ? 0 : app.rfind('.') + 1);
        Item item;
        item.id = "fp-cache-" + app;
        item.title = shortName;
        item.subtitle = "Flatpak app " + app + " · ~/.var/app/" + app + "/cache";
        item.size = size;
        item.risk = Risk::Caution;
        item.action = userDeleteAction(base, {path});
        if (ctx.flatpaksRunning.count(app)) {
            item.blocked = true;
            item.note = shortName + " is running — close it, then scan again.";
        }
        cat.items.push_back(std::move(item));
    }

    const std::string snapHome = joinPath(ctx.home, "snap");
    std::vector<std::string> snaps;
    for (const Entry& entry : readEntries(snapHome)) {
        if (entry.isDir && !entry.isSymlink)
            snaps.push_back(entry.name);
    }
    std::sort(snaps.begin(), snaps.end());
    for (const std::string& name : snaps) {
        const std::string base = joinPath(joinPath(snapHome, name), "common");
        const std::string path = joinPath(base, ".cache");
        if (!isDirectory(path) || isSymlink(path))
            continue;
        const uint64_t size = diskUsage(path);
        if (size < kMinListed) {
            ++cat.hiddenSmall;
            continue;
        }
        Item item;
        item.id = "snap-cache-" + name;
        item.title = name;
        item.subtitle = "Snap app · ~/snap/" + name + "/common/.cache";
        item.size = size;
        item.risk = Risk::Caution;
        item.action = userDeleteAction(base, {path});
        if (ctx.snapsRunning.count(name)) {
            item.blocked = true;
            item.note = name + " is running — close it, then scan again.";
        }
        cat.items.push_back(std::move(item));
    }
    std::stable_sort(cat.items.begin(), cat.items.end(),
                     [](const Item& a, const Item& b) { return a.size > b.size; });
    if (flatpakApps.empty() && snaps.empty()) {
        cat.available = false;
        cat.unavailableReason = "No Flatpak or Snap apps have stored anything in your home folder.";
    } else if (cat.hiddenSmall) {
        cat.info.push_back(std::to_string(cat.hiddenSmall) + " apps with caches under 1 MB are not listed.");
    }
    return cat;
}

// ==========================================================================
// 12. Trash
// ==========================================================================

namespace {

std::vector<std::string> trashDirs(const ScanContext& ctx)
{
    std::vector<std::string> dirs {joinPath(ctx.home, ".local/share/Trash")};
    for (const FileSystem& fs : filesystems()) {
        if (fs.mountpoint == "/")
            continue;
        const std::string dir = fs.mountpoint + "/.Trash-" + std::to_string(ctx.uid);
        if (isDirectory(dir) && !isSymlink(dir))
            dirs.push_back(dir);
    }
    std::vector<std::string> result;
    for (const std::string& dir : dirs) {
        if (isDirectory(joinPath(dir, "files")))
            result.push_back(dir);
    }
    return result;
}

} // namespace

Category scanTrash(const ScanContext& ctx)
{
    Category cat;
    cat.id = "trash";
    cat.title = "Trash";
    cat.icon = "user-trash-symbolic";
    cat.risk = Risk::Review;
    cat.explanation = {
        "Files you delete in the file manager aren't really gone — they are moved to the Trash so you can "
        "restore them.",
        "The Trash only empties when you empty it. Deleted videos, downloads and ISO files can quietly take many GB.",
        "Review first: once emptied, these files can't be restored. Each item shows where it came from and when "
        "you deleted it.",
        "Permanently deletes the selected items from your Trash (including Trash folders on other drives).",
        "",
    };
    std::vector<Item> found;
    for (const std::string& tdir : trashDirs(ctx)) {
        const std::string filesDir = joinPath(tdir, "files");
        const std::string infoDir = joinPath(tdir, "info");
        std::vector<std::string> names;
        for (const Entry& entry : readEntries(filesDir))
            names.push_back(entry.name);
        for (const std::string& name : names) {
            const std::string info = joinPath(infoDir, name + ".trashinfo");
            std::string orig;
            std::string deleted;
            if (const auto content = readFile(info)) {
                for (const std::string& raw : splitLines(*content)) {
                    if (startsWith(raw, "Path=")) {
                        orig = cutefish::base::url::percentDecoded(trim(raw.substr(5)));
                    } else if (startsWith(raw, "DeletionDate=")) {
                        deleted = trim(raw.substr(13));
                        std::replace(deleted.begin(), deleted.end(), 'T', ' ');
                        if (deleted.size() > 16)
                            deleted.resize(16);
                    }
                }
            }
            std::vector<std::string> paths {joinPath(filesDir, name)};
            if (lexists(info))
                paths.push_back(info);
            std::string where;
            if (!orig.empty() && orig[0] == '/') {
                where = dirName(orig);
            } else if (!orig.empty()) {
                where = joinPath(dirName(tdir), dirName(orig));
            } else {
                where = "unknown location";
            }
            Item item;
            item.id = "trash-" + tdir + "-" + name;
            const std::string origBase = baseName(orig);
            item.title = origBase.empty() ? name : origBase;
            item.subtitle = "From " + where + (deleted.empty() ? "" : " · deleted " + deleted);
            item.size = diskUsage(joinPath(filesDir, name));
            item.risk = Risk::Review;
            item.action = userDeleteAction(tdir, std::move(paths));
            found.push_back(std::move(item));
        }
        const std::string expunged = joinPath(tdir, "expunged");
        if (isDirectory(expunged)) {
            const uint64_t size = diskUsage(expunged);
            if (size > 4096) {
                Item item;
                item.id = "trash-" + tdir + "-expunged";
                item.title = "Half-deleted leftovers";
                item.subtitle = "Files the file manager started to delete but didn't finish";
                item.size = size;
                item.risk = Risk::Safe;
                item.selectedByDefault = true;
                item.action = userDeleteAction(tdir, {expunged});
                found.push_back(std::move(item));
            }
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const Item& a, const Item& b) { return a.size > b.size; });
    if (found.size() > 80) {
        std::vector<Item> rest(found.begin() + 79, found.end());
        found.resize(79);
        std::vector<std::string> baseOrder;
        std::map<std::string, std::vector<std::string>> mergedPaths;
        std::map<std::string, int> counts;
        std::map<std::string, uint64_t> sizes;
        for (const Item& item : rest) {
            const std::string& base = item.action.base;
            if (!mergedPaths.count(base)) {
                baseOrder.push_back(base);
                mergedPaths[base] = {};
                counts[base] = 0;
                sizes[base] = 0;
            }
            mergedPaths[base].insert(mergedPaths[base].end(), item.action.paths.begin(), item.action.paths.end());
            ++counts[base];
            sizes[base] += item.size;
        }
        for (const std::string& base : baseOrder) {
            Item item;
            item.id = "trash-rest-" + base;
            item.title = std::to_string(counts[base]) + " smaller items";
            item.subtitle = "Everything else in the Trash";
            item.risk = Risk::Review;
            item.size = sizes[base];
            item.action = userDeleteAction(base, mergedPaths[base]);
            found.push_back(std::move(item));
        }
    }
    cat.items = std::move(found);
    if (cat.items.empty())
        cat.info.push_back("The Trash is empty.");
    return cat;
}

// ==========================================================================
// Registry
// ==========================================================================

const std::vector<ScannerInfo>& scanners()
{
    static const std::vector<ScannerInfo> list = {
        {"kernels", "Old kernels", "computer-symbolic", scanKernels},
        {"package-cache", "Downloaded update files", "folder-download-symbolic", scanPackageCache},
        {"unused-packages", "Packages no longer needed", "package-x-generic-symbolic", scanUnusedPackages},
        {"snaps", "Old Snap versions", "software-update-available-symbolic", scanSnaps},
        {"flatpak", "Unused Flatpak runtimes", "application-x-addon-symbolic", scanFlatpak},
        {"journal", "System journal (logs)", "text-x-generic-symbolic", scanJournal},
        {"crashes", "Crash reports & core dumps", "dialog-warning-symbolic", scanCrashes},
        {"rotated-logs", "Old log files", "document-open-recent-symbolic", scanRotatedLogs},
        {"thumbnails", "Picture previews", "image-x-generic-symbolic", scanThumbnails},
        {"user-cache", "App caches in your home", "folder-symbolic", scanUserCache},
        {"app-caches", "Flatpak & Snap app caches", "application-x-executable-symbolic", scanAppCaches},
        {"trash", "Trash", "user-trash-symbolic", scanTrash},
    };
    return list;
}

} // namespace core
