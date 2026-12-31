// SPDX-License-Identifier: MIT
// Drives the window without a display, checks behaviour and saves a capture
// of each screen:  safe-disk-cleaner-uitest CAPTURE_FOLDER
#include "core/scanners.h"
#include "views/glyphs.h"
#include "views/mainwindow.h"

#include "base/event_loop.h"
#include "ui/application.h"
#include "ui/label.h"
#include "ui/test_input.h"
#include "ui/theme.h"
#include "ui/view.h"
#include "ui/window.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include <unistd.h>

using namespace cutefish::ui;
namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

static View* find(View* view, const std::string& name)
{
    if (!view)
        return nullptr;
    if (view->name() == name)
        return view;
    for (const auto& child : view->children()) {
        if (View* found = find(child.get(), name))
            return found;
    }
    return nullptr;
}

static Window* findWindowWith(Application& app, const std::string& name, Window* except = nullptr)
{
    for (Window* window : app.windows()) {
        if (window == except)
            continue;
        if (find(window->contentView(), name))
            return window;
    }
    return nullptr;
}

static PointF centerOf(View* view)
{
    return view->mapToWindow({view->geometry().width / 2, view->geometry().height / 2});
}

class TempDir
{
public:
    TempDir()
    {
        path_ = fs::temp_directory_path() / ("sdc-ui-" + std::to_string(::getpid()));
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

static void writeText(const std::string& path, const std::string& text)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

static void appendU32(std::string& out, uint32_t value)
{
    out.push_back(char((value >> 24) & 0xff));
    out.push_back(char((value >> 16) & 0xff));
    out.push_back(char((value >> 8) & 0xff));
    out.push_back(char(value & 0xff));
}

static void writeThumbPng(const std::string& path, const std::string& uri, size_t padBytes)
{
    std::string png;
    png.append("\x89PNG\r\n\x1a\n", 8);
    auto chunk = [&](const char* type, const std::string& data) {
        appendU32(png, uint32_t(data.size()));
        png.append(type, 4);
        png.append(data);
        appendU32(png, 0);
    };
    chunk("IHDR", std::string("\0\0\0\1\0\0\0\1\x08\x02\0\0\0", 13));
    chunk("tEXt", std::string("Thumb::URI\0", 11) + uri);
    if (padBytes)
        chunk("tEXt", std::string("Comment\0", 8) + std::string(padBytes, 'p'));
    chunk("IDAT", std::string("\0\0\0\0", 4));
    chunk("IEND", "");
    writeText(path, png);
}

static void pumpFrames(Window& window, int count = 4)
{
    static uint64_t time = 0;
    for (int i = 0; i < count; ++i)
        TestInput::presentFrame(window, time += 16'000'000);
}

static void waitUntil(Application& app, const std::function<bool()>& done, int timeoutMs = 30000)
{
    if (done())
        return;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    const int timer = app.loop().startTimer(std::chrono::milliseconds(15), true, [&] {
        if (done() || std::chrono::steady_clock::now() >= deadline)
            app.loop().quit();
    });
    app.loop().run();
    app.loop().stopTimer(timer);
}

int main(int argc, char** argv)
{
    const std::string directory = argc > 1 ? argv[1] : "captures";
    fs::create_directories(directory);

    TempDir tmp;
    const std::string home = tmp.str("home");
    // Caches: one safe (pre-selected), two caution (not pre-selected), one tiny (hidden).
    writeBlob(home + "/.cache/pip/http-v2/blob.bin", 1'400'000);
    writeBlob(home + "/.cache/mozilla/firefox/profile/cache2/blob.bin", 2'300'000);
    writeBlob(home + "/.cache/fontconfig/cache.bin", 700'000);
    writeBlob(home + "/.cache/tiny/blob.bin", 20'000);
    // A Flatpak app cache.
    writeBlob(home + "/.var/app/org.mozilla.firefox/cache/blob.bin", 1'600'000);
    // Trash with an original location and deletion date.
    writeBlob(home + "/.local/share/Trash/files/holiday-video.mp4", 1'800'000);
    writeText(home + "/.local/share/Trash/info/holiday-video.mp4.trashinfo",
              "[Trash Info]\nPath=/home/user/Videos/holiday-video.mp4\nDeletionDate=2026-11-20T14:32:10\n");
    writeBlob(home + "/.local/share/Trash/files/Tom & Jerry.mp4", 900'000);
    writeText(home + "/.local/share/Trash/info/Tom & Jerry.mp4.trashinfo",
              "[Trash Info]\nPath=/home/user/Downloads/Tom%20%26%20Jerry.mp4\nDeletionDate=2026-12-01T09:05:00\n");
    // Thumbnails: one orphan, one still-existing picture, one on an unplugged drive.
    writeBlob(home + "/Pictures/beach.jpg", 1024);
    writeThumbPng(home + "/.cache/thumbnails/normal/orphan.png",
                  "file://" + home + "/Pictures/deleted.jpg", 400'000);
    writeThumbPng(home + "/.cache/thumbnails/normal/kept.png", "file://" + home + "/Pictures/beach.jpg", 200'000);
    writeThumbPng(home + "/.cache/thumbnails/normal/usb.png", "file:///media/nobody/USBSTICK/x.jpg", 100'000);

    Application app(argc, argv, Application::Platform::Headless);
    views::registerGlyphs();

    core::ScanContext context;
    context.home = home;
    context.uid = uint32_t(::getuid());
    views::MainWindow main(context);
    Window& window = main.window();
    window.resize({1120, 760});
    main.show();
    window.grab();
    pumpFrames(window);
    check(!window.isHidden(), "window is shown");
    check(main.currentPage() == "overview", "starts on the Overview");
    View* backdrop = find(window.contentView(), "sidebar-backdrop");
    check(backdrop != nullptr, "sidebar backdrop exists");
    if (backdrop)
        check(std::abs(backdrop->geometry().height - window.size().height) < 1.0,
              "sidebar background spans the full window height");
    View* scanButton = find(window.contentView(), "scan-button");
    check(scanButton != nullptr, "refresh button exists");
    if (scanButton && backdrop) {
        const double x = scanButton->mapToWindow({0, 0}).x;
        check(x > window.size().width * 0.1 && x < backdrop->geometry().width, "refresh sits at the sidebar top right");
    }

    const auto capture = [&](const std::string& name) {
        pumpFrames(window, 2);
        window.grab().savePng(directory + "/" + name + ".png");
    };

    // Synchronous scan for deterministic captures.
    main.scanNow();
    pumpFrames(window);
    check(!main.isBusy(), "scanNow finishes immediately");
    const core::Category* cache = main.category("user-cache");
    check(cache != nullptr, "user cache scanned");
    check(main.category("app-caches") != nullptr, "app caches scanned");
    check(main.category("trash") != nullptr, "trash scanned");
    check(main.category("thumbnails") != nullptr, "thumbnails scanned");
    check(main.item("user-cache", "cache-pip") != nullptr, "pip cache listed");
    check(main.item("user-cache", "cache-pip")->selectedByDefault, "safe pip cache preselected");
    check(main.item("user-cache", "cache-mozilla") != nullptr
                  && !main.item("user-cache", "cache-mozilla")->selectedByDefault,
          "caution browser cache not preselected");
    check(main.item("trash", "trash-" + home + "/.local/share/Trash-holiday-video.mp4") != nullptr
                  || main.category("trash")->items.size() >= 2,
          "trash items listed");
    capture("1-overview");
    View* floatingBar = find(window.contentView(), "floating-bar");
    check(floatingBar != nullptr, "floating bar exists");
    if (floatingBar && backdrop) {
        const RectF bar = floatingBar->geometry();
        const double sidebarW = backdrop->geometry().width;
        check(bar.x > sidebarW && bar.right() <= window.size().width && bar.bottom() < window.size().height,
              "floating bar sits inside the main content area above the bottom edge");
        check(bar.height < window.size().height * 0.2, "floating bar is compact");
    }
    // A taller window shows the whole Overview at once, for the layout check.
    window.resize({1120, 1500});
    pumpFrames(window);
    capture("1b-overview-full");
    window.resize({1120, 760});
    pumpFrames(window);

    // Sidebar navigation by clicking.
    View* sidebarCache = find(window.contentView(), "sidebar-user-cache");
    check(sidebarCache != nullptr, "sidebar has the cache row");
    if (sidebarCache) {
        TestInput::click(window, centerOf(sidebarCache));
        pumpFrames(window);
        check(main.currentPage() == "user-cache", "clicking the sidebar opens the category");
    }
    capture("2-user-cache");

    // Back button returns to the Overview.
    View* back = find(window.contentView(), "back-button");
    check(back != nullptr && back->isVisible(), "back button visible on a category page");
    if (back) {
        TestInput::click(window, centerOf(back));
        pumpFrames(window);
        check(main.currentPage() == "overview", "back button returns to the Overview");
    }

    // Toggle a whole category from its checkbox in the Overview.
    View* ovCache = find(window.contentView(), "overview-user-cache");
    check(ovCache != nullptr, "overview has a row for the home caches");
    const uint64_t before = main.totalSelectedSize();
    if (ovCache) {
        // Click the check box area of the row: only the pip cache is selected at first, so this selects all.
        TestInput::click(window, ovCache->mapToWindow({26, ovCache->geometry().height / 2}));
        pumpFrames(window);
        check(main.selected().at("user-cache/cache-mozilla"), "checkbox selects the whole category");
        check(main.totalSelectedSize() > before, "selected size grows");
        TestInput::click(window, ovCache->mapToWindow({26, ovCache->geometry().height / 2}));
        pumpFrames(window);
        check(!main.selected().at("user-cache/cache-pip"), "second click unselects the category");
    }

    // Category pages with choices and settings.
    main.showPage("journal");
    pumpFrames(window);
    capture("3-journal");
    check(find(window.contentView(), "setting-combo-journal-limit") != nullptr, "journal setting row present");

    main.showPage("trash");
    pumpFrames(window);
    capture("4-trash");
    check(find(window.contentView(), "unselect-all-items") != nullptr, "select/unselect buttons present");

    main.showPage("user-cache");
    pumpFrames(window);
    View* selectAll = find(window.contentView(), "select-all-items");
    if (selectAll) {
        TestInput::click(window, centerOf(selectAll));
        pumpFrames(window);
        check(main.selected().at("user-cache/cache-pip") && main.selected().at("user-cache/cache-mozilla"),
              "Select all button ticks every item");
        View* unselectAll = find(window.contentView(), "unselect-all-items");
        if (unselectAll) {
            TestInput::click(window, centerOf(unselectAll));
            pumpFrames(window);
            check(!main.selected().at("user-cache/cache-pip"), "Unselect all clears the category");
        }
    }
    capture("5-user-cache");

    // Clicking an item row toggles that item only.
    View* mozillaRow = find(window.contentView(), "item-user-cache-cache-mozilla");
    check(mozillaRow != nullptr, "item row is present");
    if (mozillaRow) {
        TestInput::click(window, centerOf(mozillaRow));
        pumpFrames(window);
        check(main.selected().at("user-cache/cache-mozilla"), "clicking an item row ticks it");
        check(!main.selected().at("user-cache/cache-pip"), "other items stay unticked");
        TestInput::click(window, centerOf(mozillaRow));
        pumpFrames(window);
        check(!main.selected().at("user-cache/cache-mozilla"), "clicking again unticks it");
    }

    // Hero buttons: unselect everything, then select only the Safe items.
    main.showPage("overview");
    pumpFrames(window);
    View* none = find(window.contentView(), "select-none");
    View* safe = find(window.contentView(), "select-safe");
    check(none != nullptr && safe != nullptr, "hero buttons are present");
    if (none && safe) {
        TestInput::click(window, centerOf(none));
        pumpFrames(window);
        check(!main.selected().at("user-cache/cache-pip"), "Unselect everything clears the selection");
        TestInput::click(window, centerOf(safe));
        pumpFrames(window);
        check(main.selected().at("user-cache/cache-pip"), "Select all Safe items ticks safe caches");
        check(!main.selected().at("user-cache/cache-mozilla"), "Select all Safe items skips caution caches");
    }

    // The smallest supported window still lays out.
    window.resize({760, 560});
    pumpFrames(window);
    capture("10-narrow-overview");
    main.showPage("user-cache");
    pumpFrames(window);
    capture("11-narrow-user-cache");
    window.resize({1120, 760});
    pumpFrames(window);

    main.showPage("snaps");
    pumpFrames(window);
    capture("6-snaps-unavailable");

    // The About dialog opens from the application menu (shown here directly,
    // as the menu itself belongs to the desktop shell).
    const size_t windowsBefore = app.windows().size();
    main.showAbout();
    pumpFrames(window);
    check(app.windows().size() > windowsBefore, "About dialog opens");
    for (Window* extra : app.windows()) {
        if (extra != &window)
            extra->grab().savePng(directory + "/12-about.png");
    }

    // Confirm dialog for cleaning only the pip cache (user-side delete, no password).
    main.showPage("user-cache");
    pumpFrames(window);
    main.selectWhere([](const core::Category& cat, const core::Item& item) {
        return cat.id == "user-cache" && item.id == "cache-pip";
    });
    pumpFrames(window);
    main.confirmClean();
    pumpFrames(window);
    Window* confirmWindow = findWindowWith(app, "confirm-clean", &window);
    check(confirmWindow != nullptr, "confirmation dialog opens");
    if (confirmWindow) {
        confirmWindow->grab().savePng(directory + "/7-confirm.png");
        View* confirm = find(confirmWindow->contentView(), "confirm-clean");
        check(confirm != nullptr && confirm->isEnabled(), "Clean button enabled");
        TestInput::click(*confirmWindow, centerOf(confirm));
        View* progress = nullptr;
        Window* progressWindow = nullptr;
        waitUntil(app, [&] {
            progressWindow = findWindowWith(app, "progress-close", &window);
            progress = progressWindow ? find(progressWindow->contentView(), "progress-close") : nullptr;
            return progress && progress->isEnabled();
        }, 15000);
        check(progressWindow != nullptr, "progress dialog opens");
        check(progress && progress->isEnabled(), "progress dialog finishes");
        check(!fs::exists(home + "/.cache/pip"), "pip cache folder deleted");
        check(fs::exists(home + "/.cache/mozilla/firefox/profile/cache2/blob.bin"), "unselected cache kept");
        if (progressWindow) {
            progressWindow->grab().savePng(directory + "/8-progress.png");
            if (progress) {
                TestInput::click(*progressWindow, centerOf(progress));
                waitUntil(app, [&] { return !main.isBusy() && !main.isScanning(); }, 30000);
            }
        }
        pumpFrames(window);
        check(main.currentPage() == "overview" || main.currentPage() == "user-cache",
              "returns to the app after closing the progress dialog");
        capture("9-after-clean");
    }

    // Async scan and cancel-safety.
    main.startScan();
    waitUntil(app, [&] { return !main.isScanning(); }, 30000);
    check(!main.isScanning(), "asynchronous scan finishes");
    check(main.category("user-cache") != nullptr, "categories present after a scan");

    if (failures) {
        std::printf("%d UI check(s) failed\n", failures);
        return 1;
    }
    std::printf("All UI checks passed\n");
    return 0;
}
