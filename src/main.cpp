// SPDX-License-Identifier: MIT
#include "core/report.h"
#include "version.h"
#include "views/mainwindow.h"

#include <cstdio>
#include <string>
#include <string_view>

static void printUsage()
{
    std::printf("%s %s\n\n"
                "Usage:\n"
                "  safe-disk-cleaner            open the app\n"
                "  safe-disk-cleaner --report   scan and print what could be cleaned (changes nothing)\n"
                "  safe-disk-cleaner --version\n",
                version::kName, version::kVersion);
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
        if (arg == "--version") {
            std::printf("%s %s\n", version::kName, version::kVersion);
            return 0;
        }
        if (arg == "--report")
            return core::printReport();
    }
    return views::runApp(argc, argv);
}
