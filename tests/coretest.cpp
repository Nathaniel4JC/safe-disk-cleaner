// SPDX-License-Identifier: MIT
// Safety and behaviour tests for the core. Run: ctest --test-dir build
#include "core/cache_info.h"
#include "core/cleaner.h"
#include "core/helper_ops.h"
#include "core/model.h"
#include "core/policy.h"
#include "core/scanners.h"
#include "core/util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

using namespace core;
namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string& what)
{
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

template<typename A, typename B>
static void checkEqual(const A& actual, const B& expected, const std::string& what)
{
    if (!(actual == expected)) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

class TempDir
{
public:
    TempDir()
    {
        static int counter = 0;
        path_ = fs::temp_directory_path() / ("sdc-test-" + std::to_string(::getpid()) + "-" + std::to_string(++counter));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempDir()
    {
        std::error_code error;
        fs::remove_all(path_, error);
    }
    const fs::path& path() const { return path_; }
    std::string str(const std::string& rel = {}) const { return rel.empty() ? path_.string() : (path_ / rel).string(); }

private:
    fs::path path_;
};

static void writeFile(const std::string& path, const std::string& data)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), std::streamsize(data.size()));
}

static void writeBlob(const std::string& path, size_t bytes)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream out(path, std::ios::binary);
    std::string chunk(65536, 'x');
    while (bytes) {
        const size_t n = std::min(bytes, chunk.size());
        out.write(chunk.data(), std::streamsize(n));
        bytes -= n;
    }
}

// ---------------------------------------------------------------------------
// Kernel rules
// ---------------------------------------------------------------------------

static void testKernels()
{
    const std::vector<std::pair<std::string, std::optional<std::string>>> cases = {
        {"linux-image-6.17.0-5-generic", "6.17.0-5"},
        {"linux-modules-6.17.0-5-generic", "6.17.0-5"},
        {"linux-modules-extra-6.17.0-5-generic", "6.17.0-5"},
        {"linux-headers-6.17.0-5", "6.17.0-5"},
        {"linux-headers-6.17.0-5-generic", "6.17.0-5"},
        {"linux-hwe-6.11-headers-6.11.0-19", "6.11.0-19"},
        {"linux-modules-nvidia-580-open-6.17.0-5-generic", "6.17.0-5"},
        {"linux-objects-nvidia-580-6.17.0-5-generic", "6.17.0-5"},
        {"linux-signatures-nvidia-6.17.0-5-generic", "6.17.0-5"},
        {"linux-image-unsigned-6.17.0-5-generic", "6.17.0-5"},
        {"linux-tools-6.17.0-5-generic", "6.17.0-5"},
        // meta packages and unrelated packages must never match
        {"linux-image-generic", std::nullopt},
        {"linux-generic-hwe-24.04", std::nullopt},
        {"linux-firmware", std::nullopt},
        {"linux-libc-dev", std::nullopt},
        {"linux-tools-common", std::nullopt},
        {"linux-headers-generic", std::nullopt},
        {"linux-sound-base", std::nullopt},
    };
    for (const auto& [pkg, expected] : cases)
        checkEqual(policy::kernelVersionOfPackage(pkg), expected, "kernel version of " + pkg);

    {
        const auto plan = policy::planKernels({"6.17.0-3", "6.17.0-4", "6.17.0-5", "6.14.0-30"}, "6.17.0-5");
        checkEqual(plan.keep.size(), size_t(2), "two kernels kept");
        check(plan.keep.count("6.17.0-5") == 1, "running kernel kept");
        check(plan.keep.count("6.17.0-4") == 1, "newest fallback kept");
        check(plan.removable == std::set<std::string>({"6.17.0-3", "6.14.0-30"}), "older kernels removable");
    }
    {
        const auto plan = policy::planKernels({"6.17.0-3", "6.17.0-4", "6.17.0-5"}, "6.17.0-3");
        check(plan.keep == std::set<std::string>({"6.17.0-3", "6.17.0-5"}), "running older than newest");
        check(plan.removable == std::set<std::string>({"6.17.0-4"}), "middle kernel removable");
    }
    {
        check(policy::planKernels({"6.17.0-5"}, "6.17.0-5").removable.empty(), "single kernel never removed");
        check(policy::planKernels({"6.17.0-4", "6.17.0-5"}, "6.17.0-5").removable.empty(), "two kernels kept");
        const auto plan = policy::planKernels({"6.8.0-1", "6.17.0-4", "6.17.0-5"}, std::nullopt);
        check(plan.keep == std::set<std::string>({"6.17.0-4", "6.17.0-5"}), "two newest kept without running");
    }
    {
        const auto plan = policy::planKernels({"6.9.0-10", "6.10.0-2", "6.10.0-10"}, std::nullopt);
        check(plan.keep == std::set<std::string>({"6.10.0-10", "6.10.0-2"}), "numeric kernel sort");
    }
    {
        const auto plan = policy::planKernels({"6.17.0-3", "6.17.0-4", "6.17.0-5"}, "6.17.0-5", {"6.17.0-3"});
        check(plan.keep.count("6.17.0-3") == 1, "held kernel kept");
        check(plan.removable == std::set<std::string>({"6.17.0-4"}), "held kernel not removable");
    }
    checkEqual(policy::runningKernelVersion("6.17.0-5-generic\n"), std::optional<std::string>("6.17.0-5"),
               "running kernel version");
}

// ---------------------------------------------------------------------------
// Parsers
// ---------------------------------------------------------------------------

static void testParsers()
{
    {
        const std::string out = "NOTE: This is only a simulation!\nReading package lists...\n"
                                "Remv libfoo1 [1.2-3]\nPurg linux-image-6.17.0-3-generic [6.17.0-3.3]\n"
                                "Remv libbar:i386 [2]\nInst something [1]\n";
        checkEqual(policy::parseAptSimulation(out),
                   std::vector<std::string>({"libfoo1", "linux-image-6.17.0-3-generic", "libbar:i386"}),
                   "apt simulation parser");
    }
    {
        const std::string out = "Name      Version   Rev    Tracking         Publisher   Notes\n"
                                "core22    20250923  2133   latest/stable    canonical✓  base,disabled\n"
                                "core22    20251002  2139   latest/stable    canonical✓  base\n"
                                "firefox   143.0-1   6900   latest/stable/…  mozilla✓    disabled\n";
        const auto rows = policy::parseSnapListAll(out);
        checkEqual(rows.size(), size_t(3), "snap rows count");
        auto isDisabled = [](const policy::SnapRow& row) {
            size_t start = 0;
            while (start <= row.notes.size()) {
                const size_t comma = row.notes.find(',', start);
                if (row.notes.substr(start, comma == std::string::npos ? std::string::npos : comma - start) == "disabled")
                    return true;
                if (comma == std::string::npos)
                    break;
                start = comma + 1;
            }
            return false;
        };
        check(rows.size() == 3 && rows[0].name == "core22" && rows[0].rev == "2133" && isDisabled(rows[0]),
              "disabled snap row");
        check(rows.size() == 3 && rows[1].rev == "2139" && !isDisabled(rows[1]), "current snap row");
        check(rows.size() == 3 && rows[2].name == "firefox" && rows[2].rev == "6900" && isDisabled(rows[2]),
              "firefox disabled row");
    }
    {
        const std::string out = "\n\t\tID\tBranch\tOp\n"
                                " 1.\t   \torg.gnome.Platform\t46\tr\n"
                                " 2.\t   \torg.gnome.Platform.Locale\t46\tr\n\n"
                                "Proceed with these changes to the system installation? [Y/n]: n\n";
        const auto rows = policy::parseFlatpakUnused(out);
        checkEqual(rows.size(), size_t(2), "flatpak rows count");
        check(rows.size() == 2 && rows[0].id == "org.gnome.Platform" && !rows[0].arch && rows[0].branch == "46",
              "flatpak row without arch");
        check(policy::flatpakRefIn("runtime/org.gnome.Platform/x86_64/46", rows), "flatpak ref matches arch-less row");
        check(!policy::flatpakRefIn("runtime/org.gnome.Platform/x86_64/48", rows), "flatpak ref branch mismatch");
    }
    {
        const auto rows = policy::parseFlatpakUnused(" 1.\t   \torg.freedesktop.Platform.GL.default\ti386\t24.08\tr\n");
        check(rows.size() == 1 && rows[0].arch && *rows[0].arch == "i386" && rows[0].branch == "24.08",
              "flatpak row with arch");
        check(!policy::flatpakRefIn("runtime/org.freedesktop.Platform.GL.default/x86_64/24.08", rows),
              "flatpak arch mismatch");
        check(policy::parseFlatpakUnused("Nothing unused to uninstall\n").empty(), "nothing unused");
    }
    {
        checkEqual(policy::parseSize("1.2 GB"), std::optional<uint64_t>(1200000000ULL), "parseSize GB");
        checkEqual(policy::parseSize("512M"), std::optional<uint64_t>(512000000ULL), "parseSize M");
        checkEqual(policy::parseSize("1.00 MiB"), std::optional<uint64_t>(1048576ULL), "parseSize MiB");
        checkEqual(policy::parseSize("12.0 kB"), std::optional<uint64_t>(12000ULL), "parseSize kB");
        checkEqual(policy::parseSize("lots"), std::optional<uint64_t>(std::nullopt), "parseSize invalid");
    }
    {
        for (const std::string name : {"syslog.1", "kern.log.2.gz", "messages-20261012", "Xorg.0.log.old",
                                        "auth.log.4.xz", "dpkg.log.1", "btmp.1"})
            check(policy::isRotatedLogName(name), "rotated log yes: " + name);
        for (const std::string name : {"syslog", "kern.log", "Xorg.0.log", "dpkg.log", "lastlog", "wtmp",
                                        "alternatives.log", "boot.log", "cloud-init.log"})
            check(!policy::isRotatedLogName(name), "rotated log no: " + name);
    }
    {
        check(policy::isSnapName("gnome-46-2404"), "snap name valid");
        check(!policy::isSnapName("--purge"), "snap name refuses option");
        check(!policy::isSnapName("a;rm -rf /"), "snap name refuses command");
        check(policy::isAptPackage("libfoo1:i386"), "apt package valid");
        check(!policy::isAptPackage("-y"), "apt package refuses option");
        check(!policy::isFlatpakRef("app/org.mozilla.firefox/x86_64/stable"), "flatpak refuses app ref");
        check(policy::isFlatpakRef("runtime/org.gnome.Platform/x86_64/48"), "flatpak accepts runtime ref");
        check(policy::isSnapRevision("x123"), "snap revision valid");
        check(!policy::isSnapRevision("1;rm"), "snap revision invalid");
    }
    {
        const char* op = R"({"op":"remove-packages","manager":"apt","purpose":"kernels","packages":["linux-image-1","linux-image-2"]})";
        const auto lines = policy::previewOp(*cutefish::base::json::Value::parse(op));
        check(lines.size() == 1 && lines[0] == "apt-get purge -y linux-image-1 linux-image-2", "preview purge");
        const auto jl = policy::previewOp(*cutefish::base::json::Value::parse(R"({"op":"journal-set-limit","size":"500M"})"));
        check(jl.size() == 2 && jl[0].find("SystemMaxUse=500M") != std::string::npos, "preview journal limit");
    }
}

// ---------------------------------------------------------------------------
// Planning
// ---------------------------------------------------------------------------

static void testPlanning()
{
    Explanation expl;
    Category cat;
    cat.id = "kernels";
    cat.title = "Old kernels";
    cat.icon = "x";
    cat.risk = Risk::Safe;
    cat.explanation = expl;
    const auto opA = *cutefish::base::json::Value::parse(
            R"({"op":"remove-packages","manager":"apt","purpose":"kernels","packages":["p1","p2"]})");
    const auto opB = *cutefish::base::json::Value::parse(
            R"({"op":"remove-packages","manager":"apt","purpose":"kernels","packages":["p3"]})");
    Item a;
    a.id = "a";
    a.title = "A";
    a.size = 10;
    a.action.kind = ActionKind::Root;
    a.action.op = opA;
    a.action.merge = "packages";
    Item b = a;
    b.id = "b";
    b.title = "B";
    b.size = 20;
    b.action.op = opB;
    Item c;
    c.id = "c";
    c.title = "C";
    c.size = 99;
    c.blocked = true;
    c.action.kind = ActionKind::UserDelete;
    c.action.base = "/x";
    c.action.paths = {"/x/y"};
    cat.items = {a, b, c};

    const Plan plan = buildPlan({cat}, {{"kernels/a", true}, {"kernels/b", true}, {"kernels/c", true}}, {});
    checkEqual(plan.rootOps.size(), size_t(1), "root ops merged");
    if (!plan.rootOps.empty()) {
        std::vector<std::string> packages;
        for (const auto& value : plan.rootOps[0]["packages"].toArray())
            packages.push_back(value.toString());
        checkEqual(packages, std::vector<std::string>({"p1", "p2", "p3"}), "merged package list");
    }
    checkEqual(plan.size(), uint64_t(30), "plan size excludes blocked");
    check(plan.userDeletes.empty(), "blocked item not planned");
    checkEqual(cat.items[0].action.op["packages"].toArray().size(), size_t(2), "planning doesn't modify items");

    // A choice replaces the operation's size parameter.
    Category journal;
    journal.id = "journal";
    journal.title = "Journal";
    journal.icon = "x";
    Item j;
    j.id = "j";
    j.title = "Journal";
    j.choices = {{"100", "100M", 900}, {"500", "500M", 400}};
    j.defaultChoice = 1;
    j.action.kind = ActionKind::Root;
    j.action.op = *cutefish::base::json::Value::parse(R"({"op":"journal-vacuum","size":"500M"})");
    journal.items = {j};
    const Plan chosen = buildPlan({journal}, {{"journal/j", true}}, {{"journal/j", 0}});
    check(!chosen.rootOps.empty() && chosen.rootOps[0]["size"].toString() == "100M", "choice sets op size");
    checkEqual(chosen.size(), uint64_t(900), "choice sets plan size");
}

// ---------------------------------------------------------------------------
// User-side deletion
// ---------------------------------------------------------------------------

static void testSafeRemove()
{
    TempDir tmp;
    const std::string base = tmp.str(".cache");
    fs::create_directories(fs::path(base) / "pip" / "http");
    const std::string keep = tmp.str("Documents");
    fs::create_directories(keep);
    writeFile(fs::path(keep) / "thesis.odt", "precious");
    fs::create_directory_symlink(keep, fs::path(base) / "sneaky");
    safeRemove(fs::path(base) / "sneaky", base);
    check(fs::exists(fs::path(keep) / "thesis.odt"), "symlink delete keeps target");
    check(!fs::exists(fs::path(base) / "sneaky"), "symlink itself removed");

    bool threw = false;
    try {
        safeRemove(tmp.str("Documents"), base);
    } catch (const UnsafePath&) {
        threw = true;
    }
    check(threw, "outside path refused");
    check(fs::exists(fs::path(keep) / "thesis.odt"), "refused path untouched");

    threw = false;
    try {
        safeRemove(fs::path(base) / ".." / "Documents", base);
    } catch (const UnsafePath&) {
        threw = true;
    }
    check(threw, "dotdot path refused");

    safeRemove(fs::path(base) / "pip", base);
    check(!fs::exists(fs::path(base) / "pip"), "cache folder removed");

    // A symlinked parent inside base cannot be used to reach outside.
    fs::create_directory_symlink(keep, fs::path(base) / "escape");
    threw = false;
    try {
        safeRemove(fs::path(base) / "escape" / "thesis.odt", base);
    } catch (const UnsafePath&) {
        threw = true;
    }
    check(threw, "symlinked parent refused");
    check(fs::exists(fs::path(keep) / "thesis.odt"), "target behind symlinked parent untouched");
}

// ---------------------------------------------------------------------------
// Thumbnails and journal
// ---------------------------------------------------------------------------

static void appendU32(std::string& out, uint32_t value)
{
    out.push_back(char((value >> 24) & 0xff));
    out.push_back(char((value >> 16) & 0xff));
    out.push_back(char((value >> 8) & 0xff));
    out.push_back(char(value & 0xff));
}

static void writeThumbPng(const std::string& path, const std::string& uri)
{
    std::string png;
    png.append("\x89PNG\r\n\x1a\n", 8);
    auto chunk = [&](const char* type, const std::string& data) {
        appendU32(png, uint32_t(data.size()));
        png.append(type, 4);
        png.append(data);
        appendU32(png, 0); // CRC is not checked by the reader
    };
    chunk("IHDR", std::string("\0\0\0\1\0\0\0\1\x08\x02\0\0\0", 13));
    chunk("tEXt", std::string("Thumb::URI\0", 11) + uri);
    chunk("IDAT", std::string("\0\0\0\0", 4));
    chunk("IEND", "");
    writeFile(path, png);
}

static void testThumbnails()
{
    TempDir tmp;
    const std::string home = tmp.str("home");
    const std::string thumbs = home + "/.cache/thumbnails/normal";
    fs::create_directories(thumbs);
    const std::string existing = home + "/photo one.jpg";
    writeFile(existing, "x");
    // Percent-encode the photo path.
    std::string uri = "file://";
    for (char c : existing)
        uri += c == ' ' ? "%20" : std::string(1, c);
    writeThumbPng(thumbs + "/a.png", uri);
    writeThumbPng(thumbs + "/b.png", "file://" + home + "/deleted.jpg");
    writeThumbPng(thumbs + "/c.png", "file:///media/nobody/USBSTICK/x.jpg");
    checkEqual(pngThumbUri(thumbs + "/b.png"), std::optional<std::string>("file://" + home + "/deleted.jpg"),
               "PNG Thumb::URI");

    ScanContext ctx;
    ctx.home = home;
    ctx.uid = uint32_t(::getuid());
    const Category cat = scanThumbnails(ctx);
    const Item* orphan = nullptr;
    const Item* other = nullptr;
    for (const Item& item : cat.items) {
        if (item.id == "thumbs-orphan")
            orphan = &item;
        if (item.id == "thumbs-other")
            other = &item;
    }
    check(orphan != nullptr, "orphan previews found");
    check(other != nullptr, "other previews found");
    auto baseNames = [](const std::vector<std::string>& paths) {
        std::vector<std::string> names;
        for (const std::string& path : paths)
            names.push_back(fs::path(path).filename().string());
        std::sort(names.begin(), names.end());
        return names;
    };
    if (orphan) {
        checkEqual(baseNames(orphan->action.paths), std::vector<std::string>({"b.png"}), "orphan preview list");
        check(orphan->selectedByDefault, "orphans selected by default");
    }
    if (other) {
        checkEqual(baseNames(other->action.paths), std::vector<std::string>({"a.png", "c.png"}),
                   "offline drive and existing previews kept");
        check(!other->selectedByDefault, "other previews not preselected");
    }
}

static void testJournal()
{
    const uint64_t mb = 1000000;
    const std::vector<JournalFile> files = {
        {"old@1.journal", 300 * mb, 1, true},
        {"old@2.journal", 300 * mb, 2, true},
        {"system.journal", 400 * mb, 3, false},
    };
    checkEqual(journalVacuumEstimate(files, 500 * mb), 600 * mb, "journal vacuum 500M");
    checkEqual(journalVacuumEstimate(files, 800 * mb), 300 * mb, "journal vacuum 800M");
    checkEqual(journalVacuumEstimate(files, 2000 * mb), uint64_t(0), "journal vacuum big target");
}

static void testUserCache()
{
    TempDir tmp;
    const std::string home = tmp.str("home");
    for (const std::string name : {"mozilla", "pip", "somethingnew"})
        writeBlob(home + "/.cache/" + name + "/blob", 1'200'000);
    ScanContext ctx;
    ctx.home = home;
    ctx.uid = uint32_t(::getuid());
    ctx.procs = {"firefox"};
    const Category cat = scanUserCache(ctx);
    const Item* mozilla = nullptr;
    const Item* pip = nullptr;
    const Item* unknown = nullptr;
    for (const Item& item : cat.items) {
        if (item.id == "cache-mozilla")
            mozilla = &item;
        if (item.id == "cache-pip")
            pip = &item;
        if (item.id == "cache-somethingnew")
            unknown = &item;
    }
    check(mozilla && mozilla->blocked && !mozilla->selectedByDefault, "running app cache is locked");
    check(pip && pip->selectedByDefault, "known safe cache preselected");
    check(unknown && !unknown->selectedByDefault, "unknown cache not preselected");
}

// ---------------------------------------------------------------------------
// Helper: file deletion
// ---------------------------------------------------------------------------

static void testHelperFiles()
{
    TempDir tmp;
    const std::string base = tmp.str("log");
    const std::string outside = tmp.str("precious");
    fs::create_directories(fs::path(base) / "apt");
    fs::create_directories(outside);
    writeFile(fs::path(outside) / "shadow.1", "secret");
    writeFile(fs::path(base) / "apt" / "history.log.1.gz", std::string(5000, 'x'));

    helper::HelperContext ctx;
    const std::regex rotatedRe(R"(^[^/]+(?:\.\d{1,3}(?:\.(?:gz|xz|zst|bz2|lz4))?|\.(?:gz|xz|zst|bz2|lz4)|\.old|-\d{8}(?:\.(?:gz|xz|zst|bz2|lz4))?)$)");
    ctx.deleteGroups["test"] = {base, rotatedRe, true};
    ctx.deleteGroups["rotated-logs"] = {base, rotatedRe, true};
    ctx.now = std::time(nullptr);

    const std::string good = base + "/apt/history.log.1.gz";
    helper::safeUnlink(ctx, "test", good);
    check(!fs::exists(good), "rotated file deleted");

    auto refused = [&](const std::string& path, const std::string& what) {
        try {
            helper::safeUnlink(ctx, "test", path);
            check(false, what + " (not refused)");
        } catch (const helper::Refused&) {
            check(true, what);
        } catch (const std::exception&) {
            check(false, what + " (wrong exception)");
        }
    };
    const std::string current = base + "/syslog";
    writeFile(current, "live");
    refused(current, "refuses current log");
    check(fs::exists(current), "current log untouched");
    refused(base + "/../precious/shadow.1", "refuses dotdot");
    refused(outside + "/shadow.1", "refuses outside path");
    refused(base + "x/foo.1", "refuses prefix trick");
    check(fs::exists(outside + "/shadow.1"), "outside file untouched");

    fs::create_directory_symlink(outside, fs::path(base) / "evil");
    try {
        helper::safeUnlink(ctx, "test", base + "/evil/shadow.1");
        check(false, "symlinked directory must not be followed");
    } catch (const helper::Refused&) {
        check(false, "symlinked directory should fail as an OS error, not Refused");
    } catch (const std::exception&) {
        check(fs::exists(outside + "/shadow.1"), "symlinked directory not followed");
    }
    fs::create_symlink(fs::path(outside) / "shadow.1", fs::path(base) / "trap.1");
    refused(base + "/trap.1", "symlinked file refused");
    check(fs::exists(outside + "/shadow.1"), "symlink target untouched");

    try {
        helper::safeUnlink(ctx, "everything", "/etc/passwd");
        check(false, "unknown group refused");
    } catch (const helper::Refused&) {
        check(true, "unknown group refused");
    }

    // A fresh rotated log is left alone.
    const std::string fresh = base + "/fresh.1";
    writeFile(fresh, "new");
    bool freshRefused = false;
    try {
        helper::safeUnlink(ctx, "rotated-logs", fresh);
    } catch (const helper::Refused&) {
        freshRefused = true;
    }
    check(freshRefused, "fresh log refused");
    check(fs::exists(fresh), "fresh log untouched");

    // delete-files: skipped paths are reported, everything failing is an error.
    writeFile(base + "/dpkg.log.1", std::string(100, 'x'));
    cutefish::base::json::Value op = cutefish::base::json::Value::object(
            {{"op", "delete-files"}, {"group", "test"}, {"paths", cutefish::base::json::Value::Array{outside + "/shadow.1", base + "/dpkg.log.1"}}});
    helper::opDeleteFiles(op, ctx);
    check(!fs::exists(base + "/dpkg.log.1"), "valid file in mixed delete removed");
    check(fs::exists(outside + "/shadow.1"), "outside file in mixed delete untouched");
}

// ---------------------------------------------------------------------------
// Helper: package rules
// ---------------------------------------------------------------------------

struct FakeHelper
{
    helper::HelperContext ctx;
    std::string autoremove;
    std::string aptSimPurge;
    std::string aptSimRemove;
    std::string dpkg;
    std::string repoquery;
    std::vector<std::vector<std::string>> streamed;
    std::vector<std::vector<std::string>> captured;
    int streamRc = 0;

    FakeHelper()
    {
        ctx.capture = [this](const std::vector<std::string>& argv, int, bool) {
            captured.push_back(argv);
            CommandResult res;
            res.started = true;
            res.exitCode = 0;
            if (argv.size() >= 3 && argv[0] == "apt-get" && argv[1] == "-s" && argv[2] == "autoremove")
                res.out = autoremove;
            else if (argv.size() >= 3 && argv[0] == "apt-get" && argv[1] == "-s" && argv[2] == "purge")
                res.out = aptSimPurge;
            else if (argv.size() >= 3 && argv[0] == "apt-get" && argv[1] == "-s" && argv[2] == "remove")
                res.out = aptSimRemove;
            else if (argv[0] == "dpkg-query")
                res.out = dpkg;
            else if (argv[0] == "dnf" || argv[0] == "rpm")
                res.out = (argv[0] == "dnf") ? repoquery : "";
            return res;
        };
        ctx.stream = [this](const std::vector<std::string>& argv, int, const std::function<void(const std::string&)>&) {
            streamed.push_back(argv);
            return streamRc;
        };
    }
};

static void testHelperPackages()
{
    // Only meaningful on systems with apt-get/dpkg-query, which every supported one has.
    if (!which("apt-get") || !which("dpkg-query"))
        return;

    {
        FakeHelper fake;
        fake.autoremove = "Remv libold [1]\n";
        bool refused = false;
        try {
            helper::opRemovePackages(
                    *cutefish::base::json::Value::parse(R"({"manager":"apt","purpose":"autoremove","packages":["gnome-shell"]})"),
                    fake.ctx);
        } catch (const helper::Refused&) {
            refused = true;
        }
        check(refused, "rejects package no longer orphaned");
        check(fake.streamed.empty(), "nothing streamed for a refuted removal");
    }
    {
        FakeHelper fake;
        fake.autoremove = "Remv libold [1]\n";
        fake.aptSimRemove = "Purg libold [1]\nPurg ubuntu-desktop [1]\n";
        std::string error;
        try {
            helper::opRemovePackages(
                    *cutefish::base::json::Value::parse(R"({"manager":"apt","purpose":"autoremove","packages":["libold"]})"),
                    fake.ctx);
        } catch (const helper::Refused& e) {
            error = e.what();
        }
        check(error.find("ubuntu-desktop") != std::string::npos, "rejects when APT would remove more");
        check(fake.streamed.empty(), "nothing streamed when dry run reveals extras");
    }
    {
        FakeHelper fake;
        fake.autoremove = "Remv libold [1]\n";
        fake.aptSimRemove = "Purg libold [1]\n";
        helper::opRemovePackages(
                *cutefish::base::json::Value::parse(R"({"manager":"apt","purpose":"autoremove","packages":["libold"]})"),
                fake.ctx);
        check(fake.streamed.size() == 1
                      && fake.streamed[0] == std::vector<std::string>({"apt-get", "remove", "-y", "libold"}),
              "removes exact selection with remove (keeps config files)");
    }
    {
        FakeHelper fake;
        fake.ctx.unameRelease = "6.17.0-4-generic";
        fake.dpkg = "ii \tlinux-image-6.17.0-3-generic\n"
                    "ii \tlinux-image-6.17.0-4-generic\n"
                    "ii \tlinux-image-6.17.0-5-generic\n";
        for (const std::string pkg : {"linux-image-6.17.0-4-generic", "linux-image-6.17.0-5-generic"}) {
            bool refused = false;
            try {
                helper::opRemovePackages(
                        *cutefish::base::json::Value::parse(
                                R"({"manager":"apt","purpose":"kernels","packages":[")" + pkg + R"("]})"),
                        fake.ctx);
            } catch (const helper::Refused&) {
                refused = true;
            }
            check(refused, "never removes running or newest kernel: " + pkg);
        }
        check(fake.streamed.empty(), "kernel refusal runs nothing");
        // The old kernel is accepted (purged).
        fake.aptSimPurge = "Purg linux-image-6.17.0-3-generic [1]\n";
        helper::opRemovePackages(
                *cutefish::base::json::Value::parse(
                        R"({"manager":"apt","purpose":"kernels","packages":["linux-image-6.17.0-3-generic"]})"),
                fake.ctx);
        check(fake.streamed.size() == 1 && fake.streamed[0][1] == "purge", "old kernel purged");
    }
    {
        FakeHelper fake;
        for (const std::string& packages : {std::string("[\"-y\"]"), std::string("[\"a b\"]"), std::string("[]"),
                                            std::string("[\"$(reboot)\"]")}) {
            bool refused = false;
            try {
                helper::opRemovePackages(
                        *cutefish::base::json::Value::parse(R"({"manager":"apt","purpose":"autoremove","packages":)" + packages + "}"),
                        fake.ctx);
            } catch (const helper::Refused&) {
                refused = true;
            }
            check(refused, "bad package names are rejected: " + packages);
        }
        check(fake.streamed.empty(), "bad names run nothing");
    }
    {
        FakeHelper fake;
        for (const std::string bad : {"1K", "0", "999999G", "200M; rm -rf /"}) {
            bool refused = false;
            try {
                helper::opJournalVacuum(*cutefish::base::json::Value::parse(R"({"size":")" + bad + R"("})"), fake.ctx);
            } catch (const helper::Refused&) {
                refused = true;
            }
            check(refused, "journal value whitelisted: " + bad);
        }
        check(fake.streamed.empty(), "bad journal values run nothing");
    }
}

// ---------------------------------------------------------------------------
// Helper: request loop, fuzzing and settings
// ---------------------------------------------------------------------------

struct FuzzHelper
{
    helper::HelperContext ctx;
    std::vector<std::vector<std::string>> streamed;
    int emittedFinished = 0;
    std::vector<cutefish::base::json::Value> events;

    FuzzHelper(TempDir& tmp)
    {
        ctx.deleteGroups.clear();
        ctx.deleteGroups["crash"] = {tmp.str("var/crash"), std::regex(R"(^[^/]+\.(?:crash|upload|uploaded)$)"), false};
        ctx.deleteGroups["coredump"] = {tmp.str("var/coredump"), std::regex(R"(^core\.[^/]+$)"), false};
        ctx.deleteGroups["rotated-logs"] = {tmp.str("var/log"),
                                            std::regex(R"(^[^/]+(?:\.\d{1,3}(?:\.(?:gz|xz|zst|bz2|lz4))?|\.(?:gz|xz|zst|bz2|lz4)|\.old|-\d{8}(?:\.(?:gz|xz|zst|bz2|lz4))?)$)"),
                                            true};
        ctx.capture = [](const std::vector<std::string>&, int, bool) {
            CommandResult res;
            res.started = true;
            res.exitCode = 0;
            return res;
        };
        ctx.stream = [this](const std::vector<std::string>& argv, int, const std::function<void(const std::string&)>&) {
            streamed.push_back(argv);
            return 0;
        };
        ctx.runAsUser = [](const std::vector<std::string>&) {
            CommandResult res;
            res.started = true;
            res.exitCode = 0;
            res.out = "";
            return res;
        };
        ctx.emit = [this](const cutefish::base::json::Value& event) {
            events.push_back(event);
            if (event["event"].toString() == "finished")
                ++emittedFinished;
        };
        ctx.logLine = [this](const std::string& line) {
            ctx.emit(cutefish::base::json::Value::object({{"event", "log"}, {"line", line}}));
        };
        ctx.euid = 0;
    }
};

static void testFuzzHelper()
{
    TempDir tmp;
    const std::vector<std::string> sentinelRels = {"etc/passwd", "boot/vmlinuz-6.17.0-5-generic",
                                                   "home/user/thesis.odt", "var/log/syslog",
                                                   "var/log/journal/system.journal", "keep.crash"};
    for (const std::string& rel : sentinelRels)
        writeFile(tmp.str(rel), "important");
    fs::create_directories(fs::path(tmp.str("var/crash")));
    fs::create_directory_symlink(tmp.str("etc"), fs::path(tmp.str("var/log")) / "etc-link");

    FuzzHelper fuzz(tmp);
    static const std::vector<std::string> nasty = {
        "", " ", "-y", "--force", "-rf", "/", "/etc", "/etc/passwd", "/boot/vmlinuz", "../../../etc/shadow",
        "a;reboot", "$(rm -rf /)", "`id`", "x\ny", "x\x00y", "linux-image-generic", "systemd", "grub-efi-amd64",
        "ubuntu-desktop", "*", "?", "~", "..", ".", "core22", std::string(5000, 'x'), "ü", "runtime/../../etc/x/y",
        "runtime/org.gnome.Platform/x86_64/46\n--force", "app/org.mozilla.firefox/x86_64/stable",
    };
    const std::vector<std::string> opNames = {"pkg-cache-clean", "remove-packages", "snap-remove-revision",
                                              "snap-set-retain", "journal-vacuum", "journal-set-limit",
                                              "flatpak-uninstall", "delete-files", "rm", "exec", "", "5"};
    const std::vector<std::string> keys = {"op", "manager", "purpose", "packages", "name", "revision", "value",
                                           "size", "refs", "group", "paths"};

    std::mt19937 rng(1234);
    auto randomString = [&]() -> std::string {
        const std::string& pick = nasty[rng() % nasty.size()];
        return pick;
    };
    int totalOps = 0;
    for (int round = 0; round < 120; ++round) {
        cutefish::base::json::Value::Array ops;
        const int count = int(rng() % 4);
        for (int i = 0; i < count; ++i) {
            cutefish::base::json::Value::Object op;
            for (const std::string& key : keys) {
                if (rng() % 3)
                    continue;
                const int kind = int(rng() % 4);
                if (kind == 0) {
                    op.emplace_back(key, randomString());
                } else if (kind == 1) {
                    cutefish::base::json::Value::Array list;
                    const int n = int(rng() % 4);
                    for (int k = 0; k < n; ++k)
                        list.emplace_back(randomString());
                    if (key == "op")
                        op.emplace_back(key, opNames[rng() % opNames.size()]);
                    else
                        op.emplace_back(key, cutefish::base::json::Value(std::move(list)));
                } else if (kind == 2) {
                    op.emplace_back(key, int64_t(rng() % 1000000));
                } else {
                    op.emplace_back(key, cutefish::base::json::Value(nullptr));
                }
            }
            if (!op.empty() && std::none_of(op.begin(), op.end(), [](const auto& member) { return member.first == "op"; }))
                op.emplace_back("op", opNames[rng() % opNames.size()]);
            ops.emplace_back(cutefish::base::json::Value::object(std::move(op)));
            ++totalOps;
        }
        fuzz.streamed.clear();
        const int failures = helper::runOperations(cutefish::base::json::Value(std::move(ops)), fuzz.ctx);
        (void)failures;
    }
    for (const std::string& rel : sentinelRels)
        check(fs::exists(tmp.str(rel)), "fuzz kept sentinel " + rel);
    check(fuzz.emittedFinished == 120, "fuzz finished every request");
    check(totalOps > 0, "fuzz generated operations");

    // The helper must not execute anything unexpected: check the command whitelist.
    static const std::set<std::vector<std::string>> allowed = {
        {"apt-get", "clean"}, {"dnf", "clean", "packages"}, {"paccache", "-rk2"}, {"paccache", "-ruk0"},
        {"zypper", "--non-interactive", "clean"},
    };
    for (const auto& argv : fuzz.streamed) {
        bool ok = false;
        for (const auto& prefix : allowed) {
            if (argv.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), argv.begin())) {
                ok = true;
                break;
            }
        }
        check(ok, "fuzz command allowed: " + (argv.empty() ? "" : argv[0]));
    }

    // Unknown operation reports a failure event.
    FuzzHelper unknown(tmp);
    const std::string request = R"({"operations":[{"op":"rm-rf-slash"}]})";
    const int rc = helper::runHelperRequest(request, unknown.ctx);
    checkEqual(rc, 1, "unknown operation exit code");
    bool sawFailedDone = false;
    for (const auto& event : unknown.events) {
        if (event["event"].toString() == "done" && !event["ok"].toBool(true))
            sawFailedDone = true;
    }
    check(sawFailedDone, "unknown operation reports error");
    check(helper::runHelperRequest("not json", unknown.ctx) == 2, "malformed request");
}

static void testHelperMore()
{
    // Snap and Flatpak validators refuse bad input before running anything.
    {
        helper::HelperContext ctx;
        std::vector<std::vector<std::string>> streamed;
        ctx.stream = [&](const std::vector<std::string>& argv, int, const std::function<void(const std::string&)>&) {
            streamed.push_back(argv);
            return 0;
        };
        for (const std::string& op : {std::string(R"({"name":"--purge","revision":"12"})"),
                                      std::string(R"({"name":"firefox","revision":"1;rm"})")}) {
            bool refused = false;
            try {
                helper::opSnapRemoveRevision(*cutefish::base::json::Value::parse(op), ctx);
            } catch (const helper::Refused&) {
                refused = true;
            }
            check(refused, "bad snap revision refused: " + op);
        }
        bool refused = false;
        try {
            helper::opSnapSetRetain(*cutefish::base::json::Value::parse(R"({"value":"9"})"), ctx);
        } catch (const helper::Refused&) {
            refused = true;
        }
        check(refused, "snap refresh.retain whitelisted");
        refused = false;
        try {
            helper::opFlatpakUninstall(*cutefish::base::json::Value::parse(R"({"refs":["app/org.mozilla.firefox/x86_64/stable"]})"),
                                       ctx);
        } catch (const helper::Refused&) {
            refused = true;
        }
        check(refused, "flatpak refuses app refs");
        refused = false;
        try {
            helper::opFlatpakUninstall(*cutefish::base::json::Value::parse(R"({"refs":[]})"), ctx);
        } catch (const helper::Refused&) {
            refused = true;
        }
        check(refused, "flatpak refuses an empty list");
        check(streamed.empty(), "refused snap/flatpak operations run nothing");
    }

    // Flatpak: a declined prompt with exit code 1 is a valid unused listing; an
    // in-use runtime is skipped; other failures are refused with Flatpak's text.
    if (!which("flatpak"))
        return;
    struct FlatpakFake
    {
        helper::HelperContext ctx;
        CommandResult listing;
        std::vector<std::vector<std::string>> streamed;
        FlatpakFake()
        {
            ctx.runAsUser = [this](const std::vector<std::string>&) { return listing; };
            ctx.stream = [this](const std::vector<std::string>& argv, int, const std::function<void(const std::string&)>&) {
                streamed.push_back(argv);
                return 0;
            };
            listing.started = true;
        }
    };
    {
        FlatpakFake fake;
        fake.listing.exitCode = 1;
        fake.listing.out = "\n\t\tID\tBranch\tOp\n"
                           " 1.\t   \torg.gnome.Platform\t46\tr\n\n"
                           "Proceed with these changes to the system installation? [Y/n]: n\n";
        helper::opFlatpakUninstall(
                *cutefish::base::json::Value::parse(
                        R"({"refs":["runtime/org.gnome.Platform/x86_64/46","runtime/org.gnome.Platform/x86_64/48"]})"),
                fake.ctx);
        check(fake.streamed.size() == 1
                      && fake.streamed[0] == std::vector<std::string>({"flatpak", "uninstall", "--system", "--noninteractive",
                                                                       "runtime/org.gnome.Platform/x86_64/46"}),
              "flatpak removes only the runtimes still reported unused");
    }
    {
        FlatpakFake fake;
        fake.listing.exitCode = 1;
        fake.listing.out = "error: No installation found\n";
        std::string error;
        try {
            helper::opFlatpakUninstall(
                    *cutefish::base::json::Value::parse(R"({"refs":["runtime/org.gnome.Platform/x86_64/46"]})"), fake.ctx);
        } catch (const helper::Refused& e) {
            error = e.what();
        }
        check(error.find("No installation found") != std::string::npos, "flatpak real failure is explained");
        check(fake.streamed.empty(), "flatpak failure runs nothing");
    }
    {
        FlatpakFake fake;
        fake.listing.exitCode = 0;
        fake.listing.out = "Nothing unused to uninstall\n";
        helper::opFlatpakUninstall(
                *cutefish::base::json::Value::parse(R"({"refs":["runtime/org.gnome.Platform/x86_64/46"]})"), fake.ctx);
        check(fake.streamed.empty(), "flatpak runtime that is no longer unused is skipped");
    }
}

static void testJournalSetting()
{
    TempDir tmp;
    helper::HelperContext ctx;
    ctx.journalConfDir = tmp.str("journald.conf.d");
    ctx.journalConf = ctx.journalConfDir + "/60-safe-disk-cleaner.conf";
    std::vector<std::vector<std::string>> streamed;
    ctx.stream = [&](const std::vector<std::string>& argv, int, const std::function<void(const std::string&)>&) {
        streamed.push_back(argv);
        return 0;
    };
    helper::opJournalSetLimit(*cutefish::base::json::Value::parse(R"({"size":"200M"})"), ctx);
    const auto content = readFile(ctx.journalConf);
    check(content && content->find("SystemMaxUse=200M") != std::string::npos, "journal limit written");
    check(streamed.size() == 1 && streamed[0] == std::vector<std::string>({"systemctl", "restart", "systemd-journald"}),
          "journald restarted");
    helper::opJournalSetLimit(*cutefish::base::json::Value::parse(R"({"size":"default"})"), ctx);
    check(!fs::exists(ctx.journalConf), "default removes journal limit file");

    bool refused = false;
    try {
        helper::opJournalSetLimit(*cutefish::base::json::Value::parse(R"({"size":"100M"})"), ctx);
    } catch (const helper::Refused&) {
        refused = true;
    }
    check(refused, "journal limit whitelisted");
}

static void testHelperProgram()
{
    TempDir tmp;
    const std::string fake = tmp.str("fake-helper");
    writeFile(fake, "#!/bin/sh\nexit 0\n");
    ::chmod(fake.c_str(), 0755);
    ::setenv("SDC_HELPER", fake.c_str(), 1);
    checkEqual(helperProgram(), std::optional<std::string>(fake), "SDC_HELPER overrides the helper path");
    ::unsetenv("SDC_HELPER");
    ::setenv("SDC_HELPER", tmp.str("missing").c_str(), 1);
    check(!helperProgram() || *helperProgram() != tmp.str("missing"), "a missing SDC_HELPER is not returned");
    ::unsetenv("SDC_HELPER");
}

static void testHumanSize()
{
    checkEqual(humanSize(uint64_t(0)), std::string("0 bytes"), "humanSize 0");
    checkEqual(humanSize(uint64_t(1)), std::string("1 byte"), "humanSize 1");
    checkEqual(humanSize(uint64_t(999)), std::string("999 bytes"), "humanSize 999");
    checkEqual(humanSize(uint64_t(1000)), std::string("1.0 kB"), "humanSize kB");
    checkEqual(humanSize(uint64_t(1'200'000'000)), std::string("1.2 GB"), "humanSize GB");
}

int main()
{
    testKernels();
    testParsers();
    testPlanning();
    testSafeRemove();
    testThumbnails();
    testJournal();
    testUserCache();
    testHelperFiles();
    testHelperPackages();
    testFuzzHelper();
    testHelperMore();
    testJournalSetting();
    testHelperProgram();
    testHumanSize();
    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("All core checks passed\n");
    return 0;
}
