// SPDX-License-Identifier: MIT
#include "core/policy.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

using cutefish::base::json::Value;

namespace core::policy {
namespace {

const std::regex& aptPkgRe()
{
    static const std::regex re(R"(^[a-z0-9][a-z0-9+.-]+(?::[a-z0-9]+)?$)");
    return re;
}

const std::regex& genericPkgRe()
{
    static const std::regex re(R"(^[A-Za-z0-9_+@][A-Za-z0-9_+@.-]*$)");
    return re;
}

const std::regex& snapNameRe()
{
    static const std::regex re(R"(^[a-z0-9](?:[a-z0-9-]{0,38}[a-z0-9])?(?:_[a-z0-9]{1,10})?$)");
    return re;
}

const std::regex& snapRevRe()
{
    static const std::regex re(R"(^x?\d{1,10}$)");
    return re;
}

const std::regex& flatpakRefRe()
{
    static const std::regex re(R"(^runtime/[A-Za-z0-9_][A-Za-z0-9_.-]*/[A-Za-z0-9_]+/[A-Za-z0-9_.-]+$)");
    return re;
}

const std::regex& rotatedLogRe()
{
    static const std::regex re(R"(^[^/]+(?:\.\d{1,3}(?:\.(?:gz|xz|zst|bz2|lz4))?|\.(?:gz|xz|zst|bz2|lz4)|\.old|-\d{8}(?:\.(?:gz|xz|zst|bz2|lz4))?)$)");
    return re;
}

const std::regex& apportCrashRe()
{
    static const std::regex re(R"(^[^/]+\.(?:crash|upload|uploaded)$)");
    return re;
}

const std::regex& coredumpRe()
{
    static const std::regex re(R"(^core\.[^/]+$)");
    return re;
}

const std::regex& kernelPkgRe()
{
    static const std::regex re(
            R"(^linux-(?:(?:hwe|hwe-edge|oem|lowlatency|realtime)(?:-[\d.]+)?-)?(?:image(?:-unsigned)?|modules(?:-extra)?|headers|tools|cloud-tools|buildinfo|modules-ipu\d*(?:-[a-z]+)?|modules-nvidia-\d+(?:-server)?(?:-open)?|objects-nvidia-\d+(?:-server)?(?:-open)?|signatures-nvidia)-(\d+\.\d+\.\d+-\d+)(?:-[a-z0-9]+)?$)");
    return re;
}

const std::regex& runningKernelRe()
{
    static const std::regex re(R"(^(\d+\.\d+\.\d+-\d+))");
    return re;
}

bool fullMatch(const std::regex& re, const std::string& text)
{
    return std::regex_match(text, re);
}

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

std::vector<std::string> splitLines(const std::string& text)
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

std::vector<std::string> splitWhitespace(const std::string& text)
{
    std::vector<std::string> parts;
    std::istringstream stream(text);
    std::string part;
    while (stream >> part)
        parts.push_back(part);
    return parts;
}

uint64_t sizeUnitMultiplier(const std::string& unitLower)
{
    static const std::map<std::string, uint64_t> units = {
        {"b", 1},       {"byte", 1},    {"bytes", 1},   {"k", 1000},    {"kb", 1000},
        {"m", 1000000}, {"mb", 1000000}, {"g", 1000000000}, {"gb", 1000000000},
        {"t", 1000000000000ULL}, {"tb", 1000000000000ULL},
        {"kib", 1024},  {"mib", 1048576}, {"gib", 1073741824}, {"tib", 1099511627776ULL},
    };
    const auto it = units.find(unitLower);
    return it == units.end() ? 0 : it->second;
}

} // namespace

bool sizeOk(const std::string& value, const std::vector<std::string>& allowed)
{
    return std::find(allowed.begin(), allowed.end(), value) != allowed.end();
}

bool isAptPackage(const std::string& value)
{
    return fullMatch(aptPkgRe(), value);
}

bool isGenericPackage(const std::string& value)
{
    return fullMatch(genericPkgRe(), value);
}

bool isSnapName(const std::string& value)
{
    return fullMatch(snapNameRe(), value);
}

bool isSnapRevision(const std::string& value)
{
    return fullMatch(snapRevRe(), value);
}

bool isFlatpakRef(const std::string& value)
{
    return fullMatch(flatpakRefRe(), value);
}

bool isRotatedLogName(const std::string& value)
{
    return fullMatch(rotatedLogRe(), value);
}

bool isApportCrashName(const std::string& value)
{
    return fullMatch(apportCrashRe(), value);
}

bool isCoredumpName(const std::string& value)
{
    return fullMatch(coredumpRe(), value);
}

std::optional<std::string> kernelVersionOfPackage(const std::string& package)
{
    const std::string base = package.substr(0, package.find(':'));
    std::smatch match;
    if (!std::regex_match(base, match, kernelPkgRe()))
        return std::nullopt;
    return match[1].str();
}

std::optional<std::string> runningKernelVersion(const std::string& unameRelease)
{
    std::smatch match;
    const std::string text = trim(unameRelease);
    if (!std::regex_search(text, match, runningKernelRe()))
        return std::nullopt;
    return match[1].str();
}

std::vector<int> kernelSortKey(const std::string& version)
{
    std::vector<int> parts;
    std::string current;
    for (char c : version) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            current.push_back(c);
        } else {
            if (!current.empty())
                parts.push_back(std::atoi(current.c_str()));
            current.clear();
        }
    }
    if (!current.empty())
        parts.push_back(std::atoi(current.c_str()));
    return parts;
}

KernelPlan planKernels(const std::set<std::string>& installed, const std::optional<std::string>& running,
                       const std::set<std::string>& held)
{
    std::vector<std::string> ordered(installed.begin(), installed.end());
    std::sort(ordered.begin(), ordered.end(), [](const std::string& a, const std::string& b) {
        const std::vector<int> ka = kernelSortKey(a);
        const std::vector<int> kb = kernelSortKey(b);
        if (ka != kb)
            return ka > kb;
        return a > b;
    });

    KernelPlan plan;
    for (const std::string& version : held) {
        if (installed.count(version))
            plan.keep.insert(version);
    }
    if (running && installed.count(*running))
        plan.keep.insert(*running);
    if (!ordered.empty())
        plan.keep.insert(ordered.front());
    for (const std::string& version : ordered) {
        if (plan.keep.size() >= 2)
            break;
        plan.keep.insert(version);
    }
    for (const std::string& version : installed) {
        if (!plan.keep.count(version))
            plan.removable.insert(version);
    }
    return plan;
}

std::vector<std::string> parseAptSimulation(const std::string& output)
{
    std::vector<std::string> names;
    for (const std::string& line : splitLines(output)) {
        if (line.rfind("Remv ", 0) != 0 && line.rfind("Purg ", 0) != 0)
            continue;
        const std::vector<std::string> parts = splitWhitespace(line);
        if (parts.size() >= 2)
            names.push_back(parts[1]);
    }
    return names;
}

std::vector<SnapRow> parseSnapListAll(const std::string& output)
{
    std::vector<SnapRow> rows;
    const std::vector<std::string> lines = splitLines(output);
    if (lines.empty() || lines.front().rfind("Name", 0) != 0)
        return rows;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::vector<std::string> parts = splitWhitespace(lines[i]);
        if (parts.size() < 4)
            continue;
        SnapRow row;
        row.name = parts[0];
        row.version = parts[1];
        row.rev = parts[2];
        row.notes = parts.size() >= 6 ? parts.back() : "-";
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<FlatpakRow> parseFlatpakUnused(const std::string& output)
{
    static const std::regex numbered(R"(^\d+\.$)");
    std::vector<FlatpakRow> rows;
    for (const std::string& line : splitLines(output)) {
        std::vector<std::string> cells;
        size_t start = 0;
        while (start <= line.size()) {
            const size_t tab = line.find('\t', start);
            const std::string cell = trim(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (!cell.empty())
                cells.push_back(cell);
            if (tab == std::string::npos)
                break;
            start = tab + 1;
        }
        if (cells.size() < 4 || !std::regex_match(cells[0], numbered))
            continue;
        std::vector<std::string> rest(cells.begin() + 1, cells.end());
        FlatpakRow row;
        if (rest.size() >= 4) {
            row.id = rest[0];
            row.arch = rest[1];
            row.branch = rest[2];
        } else if (rest.size() >= 2) {
            row.id = rest[0];
            row.arch = std::nullopt;
            row.branch = rest[1];
        } else {
            continue;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

bool flatpakRefIn(const std::string& ref, const std::vector<FlatpakRow>& rows)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= ref.size()) {
        const size_t slash = ref.find('/', start);
        parts.push_back(ref.substr(start, slash == std::string::npos ? std::string::npos : slash - start));
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    if (parts.size() != 4)
        return false;
    const std::string& arch = parts[2];
    const std::string& rid = parts[1];
    const std::string& branch = parts[3];
    for (const FlatpakRow& row : rows) {
        if (row.id == rid && row.branch == branch && (!row.arch || *row.arch == arch))
            return true;
    }
    return false;
}

std::optional<uint64_t> parseSize(const std::string& text)
{
    static const std::regex re(R"(^\s*([\d.,]+)\s*([A-Za-z]*)\s*$)");
    std::smatch match;
    if (!std::regex_match(text, match, re))
        return std::nullopt;
    std::string number = match[1].str();
    std::replace(number.begin(), number.end(), ',', '.');
    char* end = nullptr;
    const double value = std::strtod(number.c_str(), &end);
    if (end == number.c_str() || *end != '\0')
        return std::nullopt;
    std::string unit = match[2].str();
    if (unit.empty())
        unit = "b";
    std::transform(unit.begin(), unit.end(), unit.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const uint64_t multiplier = sizeUnitMultiplier(unit);
    if (!multiplier)
        return std::nullopt;
    if (!std::isfinite(value) || value < 0)
        return std::nullopt;
    return uint64_t(value * double(multiplier));
}

std::vector<std::string> previewOp(const Value& op)
{
    const std::string kind = op["op"].toString();
    if (kind == "pkg-cache-clean") {
        const std::string mgr = op["manager"].toString();
        if (mgr == "apt")
            return {"apt-get clean"};
        if (mgr == "dnf")
            return {"dnf clean packages"};
        if (mgr == "pacman")
            return {"paccache -rk2   (keeps the 2 newest versions of each package)",
                    "paccache -ruk0  (removes cached packages that are not installed)"};
        if (mgr == "zypper")
            return {"zypper --non-interactive clean"};
        return {};
    }
    if (kind == "remove-packages") {
        std::string pkgs;
        for (const Value& package : op["packages"].toArray()) {
            if (!pkgs.empty())
                pkgs += ' ';
            pkgs += package.toString();
        }
        const std::string mgr = op["manager"].toString();
        if (mgr == "apt") {
            const std::string verb = op["purpose"].toString() == "kernels" ? "purge" : "remove";
            return {"apt-get " + verb + " -y " + pkgs};
        }
        if (mgr == "dnf")
            return {"dnf remove -y " + pkgs};
        if (mgr == "pacman")
            return {"pacman -R --noconfirm " + pkgs};
    }
    if (kind == "snap-remove-revision")
        return {"snap remove " + op["name"].toString() + " --revision=" + op["revision"].toString()};
    if (kind == "snap-set-retain")
        return {"snap set system refresh.retain=" + op["value"].toString()};
    if (kind == "journal-vacuum")
        return {"journalctl --vacuum-size=" + op["size"].toString()};
    if (kind == "journal-set-limit") {
        const std::string size = op["size"].toString();
        if (size == "default") {
            return {"rm /etc/systemd/journald.conf.d/60-safe-disk-cleaner.conf",
                    "systemctl restart systemd-journald"};
        }
        return {"write SystemMaxUse=" + size + " to /etc/systemd/journald.conf.d/60-safe-disk-cleaner.conf",
                "systemctl restart systemd-journald"};
    }
    if (kind == "flatpak-uninstall") {
        std::string refs;
        for (const Value& ref : op["refs"].toArray()) {
            if (!refs.empty())
                refs += ' ';
            refs += ref.toString();
        }
        return {"flatpak uninstall --system --noninteractive " + refs};
    }
    if (kind == "delete-files") {
        const auto& paths = op["paths"].toArray();
        std::vector<std::string> lines;
        if (paths.size() <= 6) {
            for (const Value& path : paths)
                lines.push_back("rm " + path.toString());
        } else {
            for (size_t i = 0; i < 5 && i < paths.size(); ++i)
                lines.push_back("rm " + paths[i].toString());
            lines.push_back("… and " + std::to_string(paths.size() - 5) + " more files");
        }
        return lines;
    }
    return {op.serialize()};
}

const std::map<std::string, DeleteGroup>& deleteGroups()
{
    static const std::map<std::string, DeleteGroup> groups = {
        {"crash", {"/var/crash", apportCrashRe(), false}},
        {"coredump", {"/var/lib/systemd/coredump", coredumpRe(), false}},
        {"rotated-logs", {"/var/log", rotatedLogRe(), true}},
    };
    return groups;
}

} // namespace core::policy
