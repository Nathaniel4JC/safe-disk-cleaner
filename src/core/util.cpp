// SPDX-License-Identifier: MIT
#include "core/util.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <mutex>
#include <poll.h>
#include <regex>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace core {
namespace {

void ignoreSigpipeOnce()
{
    static std::once_flag once;
    std::call_once(once, [] { std::signal(SIGPIPE, SIG_IGN); });
}

std::string resolveProgram(const std::string& name)
{
    if (name.empty())
        return {};
    if (name.find('/') != std::string::npos)
        return access(name.c_str(), X_OK) == 0 ? name : std::string();
    return which(name).value_or(std::string());
}

std::optional<std::string> searchPath(const std::string& name)
{
    // Fixed system search path, never the user's PATH.
    const std::string list = kSafePath;
    size_t start = 0;
    while (start <= list.size()) {
        const size_t colon = list.find(':', start);
        const std::string dir = list.substr(start, colon == std::string::npos ? std::string::npos : colon - start);
        if (!dir.empty()) {
            const std::string candidate = dir + "/" + name;
            struct stat st {};
            if (::stat(candidate.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(candidate.c_str(), X_OK) == 0)
                return candidate;
        }
        if (colon == std::string::npos)
            break;
        start = colon + 1;
    }
    return std::nullopt;
}

void setCEnv(bool cLocale)
{
    if (!cLocale)
        return;
    ::setenv("LC_ALL", "C", 1);
    ::setenv("LANG", "C", 1);
    ::setenv("LANGUAGE", "C", 1);
}

std::vector<std::string> argStorage(const std::string& exe, const std::vector<std::string>& argv)
{
    std::vector<std::string> storage;
    storage.reserve(argv.size() + 1);
    storage.push_back(argv.empty() ? exe : argv[0]);
    for (size_t i = 1; i < argv.size(); ++i)
        storage.push_back(argv[i]);
    return storage;
}

void execChild(const std::string& exe, std::vector<std::string>& storage)
{
    std::vector<char*> args;
    args.reserve(storage.size() + 1);
    for (std::string& s : storage)
        args.push_back(s.data());
    args.push_back(nullptr);
    ::execv(exe.c_str(), args.data());
    _exit(127);
}

int statusToExitCode(int status)
{
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
}

bool setNonBlocking(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Waits for the child until the deadline; kills it when time runs out.
int finishChild(pid_t pid, std::chrono::steady_clock::time_point deadline, bool& timedOut)
{
    timedOut = false;
    for (;;) {
        int status = 0;
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid)
            return statusToExitCode(status);
        if (done < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            timedOut = true;
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            return -1;
        }
        ::usleep(2000);
    }
}

std::string unescapeMountField(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 3 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '7'
            && text[i + 2] >= '0' && text[i + 2] <= '7' && text[i + 3] >= '0' && text[i + 3] <= '7') {
            out.push_back(char((text[i + 1] - '0') * 64 + (text[i + 2] - '0') * 8 + (text[i + 3] - '0')));
            i += 3;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

} // namespace

std::string humanSize(uint64_t bytes)
{
    if (bytes < 1000)
        return bytes == 1 ? "1 byte" : std::to_string(bytes) + " bytes";
    double value = double(bytes);
    static const char* units[] = {"kB", "MB", "GB", "TB"};
    for (int i = 0; i < 4; ++i) {
        value /= 1000.0;
        if (value < 1000.0 || i == 3) {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.1f %s", value, units[i]);
            return buffer;
        }
    }
    return std::to_string(bytes) + " bytes";
}

std::string humanSize(std::optional<uint64_t> bytes)
{
    return bytes ? humanSize(*bytes) : "?";
}

std::optional<std::string> which(const std::string& name)
{
    if (name.find('/') != std::string::npos) {
        if (::access(name.c_str(), X_OK) == 0)
            return name;
        return std::nullopt;
    }
    return searchPath(name);
}

CommandResult runCommand(const std::vector<std::string>& argv, int timeoutSeconds, const std::string& stdinText,
                         bool cLocale)
{
    ignoreSigpipeOnce();
    CommandResult result;
    if (argv.empty())
        return result;
    const std::string exe = resolveProgram(argv[0]);
    if (exe.empty())
        return result;

    int inPipe[2] = {-1, -1};
    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    if (::pipe2(inPipe, O_CLOEXEC) != 0)
        return result;
    if (::pipe2(outPipe, O_CLOEXEC) != 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        return result;
    }
    if (::pipe2(errPipe, O_CLOEXEC) != 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        return result;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        for (int* fd : {&inPipe[0], &inPipe[1], &outPipe[0], &outPipe[1], &errPipe[0], &errPipe[1]})
            ::close(*fd);
        return result;
    }
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_DFL);
        ::dup2(inPipe[0], STDIN_FILENO);
        ::dup2(outPipe[1], STDOUT_FILENO);
        ::dup2(errPipe[1], STDERR_FILENO);
        for (int fd : {inPipe[0], inPipe[1], outPipe[0], outPipe[1], errPipe[0], errPipe[1]})
            ::close(fd);
        setCEnv(cLocale);
        auto storage = argStorage(exe, argv);
        execChild(exe, storage);
    }

    result.started = true;
    ::close(inPipe[0]);
    ::close(outPipe[1]);
    ::close(errPipe[1]);
    setNonBlocking(inPipe[1]);
    setNonBlocking(outPipe[0]);
    setNonBlocking(errPipe[0]);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(1, timeoutSeconds));
    std::string input = stdinText;
    size_t inputOffset = 0;
    if (input.empty())
        ::close(inPipe[1]);
    int stdinFd = input.empty() ? -1 : inPipe[1];
    int stdoutFd = outPipe[0];
    int stderrFd = errPipe[0];
    bool timedOut = false;

    auto closeFd = [](int& fd) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    };

    while (stdoutFd >= 0 || stderrFd >= 0 || stdinFd >= 0) {
        std::vector<pollfd> fds;
        if (stdoutFd >= 0)
            fds.push_back({stdoutFd, POLLIN, 0});
        if (stderrFd >= 0)
            fds.push_back({stderrFd, POLLIN, 0});
        if (stdinFd >= 0)
            fds.push_back({stdinFd, POLLOUT, 0});

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            timedOut = true;
            break;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const int ready = ::poll(fds.data(), fds.size(), int(std::min<long long>(remaining, 200)));
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (ready == 0)
            continue;

        for (const pollfd& pfd : fds) {
            if (pfd.fd == stdoutFd && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
                char buffer[8192];
                const ssize_t n = ::read(stdoutFd, buffer, sizeof buffer);
                if (n > 0)
                    result.out.append(buffer, size_t(n));
                else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
                    closeFd(stdoutFd);
            } else if (pfd.fd == stderrFd && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
                char buffer[8192];
                const ssize_t n = ::read(stderrFd, buffer, sizeof buffer);
                if (n > 0)
                    result.err.append(buffer, size_t(n));
                else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
                    closeFd(stderrFd);
            } else if (pfd.fd == stdinFd && (pfd.revents & (POLLOUT | POLLERR | POLLHUP))) {
                const ssize_t n = ::write(stdinFd, input.data() + inputOffset, input.size() - inputOffset);
                if (n > 0) {
                    inputOffset += size_t(n);
                    if (inputOffset >= input.size())
                        closeFd(stdinFd);
                } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
                    closeFd(stdinFd);
                }
            }
        }
    }
    closeFd(stdoutFd);
    closeFd(stderrFd);
    closeFd(stdinFd);
    if (timedOut) {
        ::kill(pid, SIGKILL);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
    }
    result.timedOut = timedOut;
    if (timedOut) {
        result.exitCode = -1;
    } else {
        bool waitTimedOut = false;
        result.exitCode = finishChild(pid, deadline, waitTimedOut);
        result.timedOut = result.timedOut || waitTimedOut;
    }
    return result;
}

int runStreaming(const std::vector<std::string>& argv, int timeoutSeconds,
                 const std::function<void(const std::string&)>& onLine, bool cLocale, std::string* error,
                 const std::string& stdinText)
{
    ignoreSigpipeOnce();
    std::string unused;
    std::string& errorOut = error ? *error : unused;
    if (argv.empty()) {
        errorOut = "no program given";
        return -1;
    }
    const std::string exe = resolveProgram(argv[0]);
    if (exe.empty()) {
        errorOut = argv[0] + " is not installed";
        return -1;
    }
    int inPipe[2] = {-1, -1};
    int outPipe[2] = {-1, -1};
    if (::pipe2(inPipe, O_CLOEXEC) != 0) {
        errorOut = std::strerror(errno);
        return -1;
    }
    if (::pipe2(outPipe, O_CLOEXEC) != 0) {
        errorOut = std::strerror(errno);
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        return -1;
    }
    const pid_t pid = ::fork();
    if (pid < 0) {
        errorOut = std::strerror(errno);
        for (int fd : {inPipe[0], inPipe[1], outPipe[0], outPipe[1]})
            ::close(fd);
        return -1;
    }
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_DFL);
        ::dup2(inPipe[0], STDIN_FILENO);
        ::dup2(outPipe[1], STDOUT_FILENO);
        ::dup2(outPipe[1], STDERR_FILENO);
        for (int fd : {inPipe[0], inPipe[1], outPipe[0], outPipe[1]})
            ::close(fd);
        setCEnv(cLocale);
        auto storage = argStorage(exe, argv);
        execChild(exe, storage);
    }
    ::close(inPipe[0]);
    ::close(outPipe[1]);
    setNonBlocking(outPipe[0]);
    setNonBlocking(inPipe[1]);
    size_t inputOffset = 0;
    int stdinFd = -1;
    if (stdinText.empty()) {
        ::close(inPipe[1]);
    } else {
        stdinFd = inPipe[1];
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(1, timeoutSeconds));
    std::string pending;
    bool timedOut = false;
    auto emitLines = [&](bool flushAll) {
        size_t newline = 0;
        while ((newline = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, newline);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            pending.erase(0, newline + 1);
            if (onLine)
                onLine(line);
        }
        if (flushAll && !pending.empty()) {
            if (pending.back() == '\r')
                pending.pop_back();
            if (onLine)
                onLine(pending);
            pending.clear();
        }
    };

    int fd = outPipe[0];
    while (fd >= 0 || stdinFd >= 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            timedOut = true;
            break;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        std::vector<pollfd> fds;
        if (fd >= 0)
            fds.push_back({fd, POLLIN, 0});
        if (stdinFd >= 0)
            fds.push_back({stdinFd, POLLOUT, 0});
        const int ready = ::poll(fds.data(), fds.size(), int(std::min<long long>(remaining, 200)));
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (ready == 0)
            continue;
        for (const pollfd& pfd : fds) {
            if (pfd.fd == fd && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
                char buffer[8192];
                const ssize_t n = ::read(fd, buffer, sizeof buffer);
                if (n > 0) {
                    pending.append(buffer, size_t(n));
                    emitLines(false);
                } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                    ::close(fd);
                    fd = -1;
                }
            } else if (pfd.fd == stdinFd && (pfd.revents & (POLLOUT | POLLERR | POLLHUP))) {
                const ssize_t n = ::write(stdinFd, stdinText.data() + inputOffset, stdinText.size() - inputOffset);
                if (n > 0) {
                    inputOffset += size_t(n);
                    if (inputOffset >= stdinText.size()) {
                        ::close(stdinFd);
                        stdinFd = -1;
                    }
                } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
                    ::close(stdinFd);
                    stdinFd = -1;
                }
            }
        }
    }
    if (fd >= 0)
        ::close(fd);
    if (stdinFd >= 0)
        ::close(stdinFd);
    emitLines(true);

    if (timedOut) {
        ::kill(pid, SIGKILL);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        errorOut = "timed out";
        return -1;
    }
    bool waitTimedOut = false;
    const int code = finishChild(pid, deadline, waitTimedOut);
    if (waitTimedOut)
        errorOut = "timed out";
    return code;
}

uint64_t diskUsage(const std::string& path, bool oneFilesystem)
{
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0)
        return 0;
    uint64_t total = uint64_t(st.st_blocks) * 512;
    if (!S_ISDIR(st.st_mode))
        return total;
    const dev_t device = st.st_dev;
    std::set<std::pair<dev_t, ino_t>> seen;
    std::vector<std::string> stack {path};
    while (!stack.empty()) {
        const std::string current = std::move(stack.back());
        stack.pop_back();
        DIR* dir = ::opendir(current.c_str());
        if (!dir)
            continue;
        while (dirent* entry = ::readdir(dir)) {
            if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0)
                continue;
            const std::string child = current + "/" + entry->d_name;
            struct stat est {};
            if (::lstat(child.c_str(), &est) != 0)
                continue;
            if (oneFilesystem && est.st_dev != device)
                continue;
            if (est.st_nlink > 1 && !S_ISDIR(est.st_mode)) {
                const auto key = std::make_pair(est.st_dev, est.st_ino);
                if (seen.count(key))
                    continue;
                seen.insert(key);
            }
            total += uint64_t(est.st_blocks) * 512;
            if (S_ISDIR(est.st_mode))
                stack.push_back(child);
        }
        ::closedir(dir);
    }
    return total;
}

namespace {

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::vector<int> processIds()
{
    std::vector<int> pids;
    DIR* dir = ::opendir("/proc");
    if (!dir)
        return pids;
    while (dirent* entry = ::readdir(dir)) {
        if (!entry->d_name[0] || entry->d_name[0] < '0' || entry->d_name[0] > '9')
            continue;
        char* end = nullptr;
        const long pid = std::strtol(entry->d_name, &end, 10);
        if (end && *end == '\0' && pid > 0)
            pids.push_back(int(pid));
    }
    ::closedir(dir);
    return pids;
}

} // namespace

std::set<std::string> runningProcessNames()
{
    std::set<std::string> names;
    for (int pid : processIds()) {
        const std::string base = "/proc/" + std::to_string(pid);
        if (auto comm = readFile(base + "/comm", 4096)) {
            std::string name = trim(*comm);
            if (!name.empty())
                names.insert(lower(name));
        }
        std::ifstream cmdline(base + "/cmdline", std::ios::binary);
        if (cmdline) {
            std::string argv0;
            std::getline(cmdline, argv0, '\0');
            if (!argv0.empty()) {
                const size_t slash = argv0.find_last_of('/');
                names.insert(lower(slash == std::string::npos ? argv0 : argv0.substr(slash + 1)));
            }
        }
    }
    return names;
}

std::set<std::string> runningSnaps()
{
    std::set<std::string> snaps;
    static const std::regex re(R"(snap\.([a-z0-9-]+(?:_[a-z0-9]+)?)\.)");
    for (int pid : processIds()) {
        const auto content = readFile("/proc/" + std::to_string(pid) + "/cgroup", 1024 * 1024);
        if (!content)
            continue;
        for (auto it = std::sregex_iterator(content->begin(), content->end(), re); it != std::sregex_iterator(); ++it)
            snaps.insert((*it)[1].str());
    }
    return snaps;
}

std::set<std::string> runningFlatpaks()
{
    const CommandResult res = runCommand({"flatpak", "ps", "--columns=application"}, 15);
    std::set<std::string> apps;
    if (!res.ok())
        return apps;
    for (const std::string& line : splitLines(res.out)) {
        const std::string app = trim(line);
        if (!app.empty() && app != "Application")
            apps.insert(app);
    }
    return apps;
}

bool isSystemd()
{
    struct stat st {};
    return ::stat("/run/systemd/system", &st) == 0 && S_ISDIR(st.st_mode);
}

std::string osPrettyName()
{
    if (const auto content = readFile("/etc/os-release")) {
        for (const std::string& line : splitLines(*content)) {
            if (line.rfind("PRETTY_NAME=", 0) != 0)
                continue;
            std::string value = line.substr(12);
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                value.erase(value.begin());
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
                value.pop_back();
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
                value = value.substr(1, value.size() - 2);
            return value;
        }
    }
    return "Linux";
}

std::string homeDirectory()
{
    if (const char* home = std::getenv("HOME"); home && *home)
        return home;
    return "/";
}

uint32_t currentUid()
{
    return uint32_t(::getuid());
}

std::vector<FileSystem> filesystems()
{
    static const std::set<std::string> skipFs = {"squashfs", "tmpfs", "devtmpfs", "overlay", "proc", "sysfs",
                                                 "fuse.snapfuse", "iso9660", "udf", "nsfs", "ramfs", "efivarfs"};
    std::vector<FileSystem> result;
    std::set<dev_t> seen;
    const auto content = readFile("/proc/self/mounts");
    if (!content)
        return result;
    for (const std::string& line : splitLines(*content)) {
        const std::vector<std::string> parts = [&] {
            std::vector<std::string> out;
            std::istringstream stream(line);
            std::string part;
            while (stream >> part)
                out.push_back(part);
            return out;
        }();
        if (parts.size() < 3)
            continue;
        const std::string device = parts[0];
        const std::string mountpoint = unescapeMountField(parts[1]);
        const std::string fstype = parts[2];
        if (skipFs.count(fstype) || device.rfind("/dev/", 0) != 0 || device.rfind("/dev/loop", 0) == 0)
            continue;
        if (mountpoint.rfind("/snap/", 0) == 0 || mountpoint.rfind("/var/snap/", 0) == 0
            || mountpoint.rfind("/run/user/", 0) == 0)
            continue;
        struct stat st {};
        if (::stat(mountpoint.c_str(), &st) != 0 || seen.count(st.st_dev))
            continue;
        struct statvfs usage {};
        if (::statvfs(mountpoint.c_str(), &usage) != 0)
            continue;
        seen.insert(st.st_dev);
        FileSystem fs;
        fs.mountpoint = mountpoint;
        fs.device = device;
        fs.fstype = fstype;
        fs.total = uint64_t(usage.f_blocks) * uint64_t(usage.f_frsize);
        fs.free = uint64_t(usage.f_bavail) * uint64_t(usage.f_frsize);
        fs.used = fs.total >= uint64_t(usage.f_bfree) * uint64_t(usage.f_frsize)
                ? fs.total - uint64_t(usage.f_bfree) * uint64_t(usage.f_frsize)
                : 0;
        result.push_back(std::move(fs));
    }
    std::sort(result.begin(), result.end(), [](const FileSystem& a, const FileSystem& b) {
        if ((a.mountpoint == "/") != (b.mountpoint == "/"))
            return a.mountpoint == "/";
        return a.mountpoint < b.mountpoint;
    });
    return result;
}

uint64_t totalFreeBytes()
{
    uint64_t sum = 0;
    for (const FileSystem& fs : filesystems())
        sum += fs.free;
    return sum;
}

std::optional<std::string> readFile(const std::string& path, size_t limit)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return std::nullopt;
    std::string content;
    content.resize(limit);
    file.read(content.data(), std::streamsize(limit));
    content.resize(size_t(file.gcount()));
    return content;
}

std::string joinPath(const std::string& a, const std::string& b)
{
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    if (a.back() == '/')
        return a + (b.front() == '/' ? b.substr(1) : b);
    return a + (b.front() == '/' ? b : "/" + b);
}

std::string baseName(const std::string& path)
{
    if (path.empty())
        return {};
    size_t end = path.size();
    while (end > 1 && path[end - 1] == '/')
        --end;
    const size_t slash = path.rfind('/', end - 1);
    if (slash == std::string::npos)
        return path.substr(0, end);
    if (slash + 1 >= end)
        return "/";
    return path.substr(slash + 1, end - slash - 1);
}

std::string dirName(const std::string& path)
{
    if (path.empty())
        return {};
    size_t end = path.size();
    while (end > 1 && path[end - 1] == '/')
        --end;
    const size_t slash = path.rfind('/', end - 1);
    if (slash == std::string::npos)
        return ".";
    if (slash == 0)
        return "/";
    return path.substr(0, slash);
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

bool isDirectory(const std::string& path)
{
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isSymlink(const std::string& path)
{
    struct stat st {};
    return ::lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

bool pathExists(const std::string& path)
{
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0;
}

bool lexists(const std::string& path)
{
    struct stat st {};
    return ::lstat(path.c_str(), &st) == 0;
}

} // namespace core
