// SPDX-License-Identifier: MIT
#include "core/report.h"

#include "core/model.h"
#include "core/scanners.h"
#include "core/util.h"
#include "version.h"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace core {
namespace {

std::string wrapText(const std::string& text, const std::string& indent = "    ", size_t width = 100)
{
    std::vector<std::string> out;
    for (const std::string& paragraph : splitLines(text)) {
        if (paragraph.empty()) {
            out.push_back(indent);
            continue;
        }
        std::istringstream words(paragraph);
        std::string word;
        std::string line = indent;
        bool first = true;
        while (words >> word) {
            if (!first && line.size() + 1 + word.size() > width) {
                out.push_back(line);
                line = indent + word;
            } else {
                if (!first)
                    line += ' ';
                line += word;
            }
            first = false;
        }
        out.push_back(line);
    }
    std::string joined;
    for (size_t i = 0; i < out.size(); ++i) {
        if (i)
            joined += '\n';
        joined += out[i];
    }
    return joined;
}

} // namespace

int printReport()
{
    std::cout << "Safe Disk Cleaner — report for " << osPrettyName() << "  (nothing is changed)\n\n";
    for (const FileSystem& fs : filesystems()) {
        std::cout << "  " << std::left << std::setw(12) << fs.mountpoint << std::right << " " << std::setw(9)
                  << humanSize(fs.used) << " used of " << std::setw(9) << humanSize(fs.total) << " ("
                  << int(fs.fraction() * 100) << "%)\n";
    }
    std::cout << "\n";

    const ScanContext ctx = ScanContext::create();
    const std::vector<Category> categories = scanAll(ctx);
    uint64_t total = 0;
    for (const Category& cat : categories) {
        std::cout << std::string(100, '=') << "\n";
        if (!cat.available) {
            std::cout << cat.title << ": not needed here — " << cat.unavailableReason << "\n";
            continue;
        }
        total += cat.total();
        std::cout << cat.title << ": " << humanSize(cat.total()) << "  [" << riskLabel(cat.risk) << "]\n";
        if (!cat.error.empty())
            std::cout << wrapText("ERROR: " + cat.error) << "\n";
        for (const std::string& warning : cat.warnings)
            std::cout << wrapText("WARNING: " + warning) << "\n";
        const Explanation& e = cat.explanation;
        for (const auto& [heading, body] : std::vector<std::pair<const char*, const std::string>> {
                     {"What is it?", e.what},
                     {"Why does it grow?", e.why},
                     {"Safe?", e.safe},
                     {"What the app does", e.how},
                     {"Tip", e.tip}}) {
            if (body.empty())
                continue;
            std::cout << "  " << heading << "\n" << wrapText(body) << "\n";
        }
        for (const std::string& line : cat.info)
            std::cout << wrapText("• " + line, "  ") << "\n";
        const size_t shown = std::min<size_t>(25, cat.items.size());
        for (size_t i = 0; i < shown; ++i) {
            const Item& item = cat.items[i];
            const std::string mark = item.selectedByDefault ? "[x]" : "[ ]";
            const std::string note = item.note.empty() ? "" : "  ⚠ " + item.note;
            std::cout << "  " << mark << " " << std::setw(9) << std::right << humanSize(item.chosenSize(item.defaultChoice))
                      << std::left << "  " << item.title << "  (" << riskLabel(item.risk) << ")" << note << "\n";
            if (!item.subtitle.empty())
                std::cout << wrapText(item.subtitle, "                  ") << "\n";
        }
        if (cat.items.size() > 25)
            std::cout << "      … and " << (cat.items.size() - 25) << " more\n";
    }
    std::cout << std::string(100, '=') << "\n";
    std::cout << "Total that could be freed: " << humanSize(total) << "\n";
    return 0;
}

} // namespace core
