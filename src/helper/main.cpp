// SPDX-License-Identifier: MIT
// Privileged helper, started through pkexec (one password prompt per clean).
//
// Reads a JSON list of operations on stdin and writes one JSON event per line
// on stdout. It does NOT trust the app: every operation is validated again
// here, against a fixed whitelist, with fresh data from the system.
#include "core/helper_ops.h"
#include "core/policy.h"
#include "core/util.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

int main()
{
    std::signal(SIGPIPE, SIG_IGN);

    core::helper::HelperContext ctx;
    // Capture PKEXEC_UID and root-ness before the environment is cleared.
    ctx.euid = uint32_t(::geteuid());
    if (ctx.euid != 0) {
        ctx.emit(cutefish::base::json::Value::object(
                {{"event", "fatal"}, {"error", "The helper must be started as root (through pkexec)."}}));
        return 2;
    }

    ::clearenv();
    ::setenv("PATH", core::kSafePath, 1);
    ::setenv("LC_ALL", "C", 1);
    ::setenv("LANG", "C", 1);
    ::setenv("HOME", "/root", 1);
    ::umask(022);

    std::string input;
    char buffer[8192];
    const size_t limit = core::policy::kMaxHelperInput;
    while (input.size() <= limit) {
        const size_t n = std::fread(buffer, 1, sizeof buffer, stdin);
        if (n == 0)
            break;
        input.append(buffer, n);
    }
    if (input.size() > limit) {
        ctx.emit(cutefish::base::json::Value::object({{"event", "fatal"}, {"error", "Request too large"}}));
        return 2;
    }
    return core::helper::runHelperRequest(input, ctx);
}
