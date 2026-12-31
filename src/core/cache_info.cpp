// SPDX-License-Identifier: MIT
#include "core/cache_info.h"

namespace core {

namespace {

const char* const kBrowserNote =
        "Web pages, images and scripts the browser saved so sites load faster. "
        "Logins, bookmarks, history and passwords are NOT stored here. "
        "Sites will load a little slower the first time after cleaning.";

const char* const kMesaDescription =
        "Pre-compiled graphics code for games and apps on AMD/Intel GPUs. Deleting it "
        "makes games stutter for a while until shaders are compiled again.";

} // namespace

const std::map<std::string, KnownCache>& knownCaches()
{
    static const std::map<std::string, KnownCache> caches = {
        // Browsers & mail
        {"mozilla", {"Firefox web cache", kBrowserNote, Risk::Caution, {"firefox", "firefox-bin"}}},
        {"google-chrome", {"Google Chrome web cache", kBrowserNote, Risk::Caution, {"chrome", "google-chrome"}}},
        {"chromium", {"Chromium web cache", kBrowserNote, Risk::Caution, {"chromium", "chromium-browser"}}},
        {"BraveSoftware", {"Brave web cache", kBrowserNote, Risk::Caution, {"brave", "brave-browser"}}},
        {"vivaldi", {"Vivaldi web cache", kBrowserNote, Risk::Caution, {"vivaldi-bin", "vivaldi"}}},
        {"microsoft-edge", {"Microsoft Edge web cache", kBrowserNote, Risk::Caution, {"msedge", "microsoft-edge"}}},
        {"opera", {"Opera web cache", kBrowserNote, Risk::Caution, {"opera"}}},
        {"epiphany", {"GNOME Web cache", kBrowserNote, Risk::Caution, {"epiphany"}}},
        {"thunderbird", {"Thunderbird cache",
                         "Temporary data from Thunderbird. Your mail is stored elsewhere and is not touched.",
                         Risk::Caution, {"thunderbird"}}},
        {"evolution", {"Evolution mail cache",
                       "Evolution keeps OFFLINE COPIES of your mail and calendars here. They will be re-downloaded "
                       "from the server, but anything only stored locally could be lost. Review first.",
                       Risk::Review, {"evolution"}}},
        // Desktop
        {"tracker3", {"GNOME search index",
                      "The index that lets the Activities search find your files instantly. It is rebuilt "
                      "automatically; the computer may be busy for a while afterwards.",
                      Risk::Caution, {}}},
        {"fontconfig", {"Font cache",
                        "A list of installed fonts so programs start quickly. Rebuilt automatically in seconds.",
                        Risk::Safe, {}}},
        {"gstreamer-1.0", {"Multimedia plugin registry",
                           "A list of audio/video plugins. Rebuilt automatically the next time media plays.",
                           Risk::Safe, {}}},
        {"ibus", {"Input method cache", "Keyboard input method data. Rebuilt automatically.", Risk::Safe, {}}},
        {"gnome-software", {"GNOME Software cache",
                            "App icons, screenshots and update information shown in the Software app. "
                            "Downloaded again when needed.",
                            Risk::Safe, {"gnome-software"}}},
        {"ubuntu-report", {"Ubuntu report data", "Leftover data from Ubuntu's optional system report.", Risk::Safe, {}}},
        {"libgweather", {"Weather cache", "Recent weather data. Downloaded again.", Risk::Safe, {}}},
        {"babl", {"Image library cache", "Speed-up data for GIMP's colour library. Rebuilt automatically.",
                  Risk::Safe, {}}},
        {"gnome-desktop-thumbnailer", {"Thumbnailer temp files", "Temporary files from making previews.",
                                       Risk::Safe, {}}},
        {"obexd", {"Bluetooth transfer temp files", "Temporary files from Bluetooth file transfers.",
                   Risk::Safe, {}}},
        {"flatpak", {"Flatpak temporary data", "Temporary data from installing or updating Flatpak apps.",
                     Risk::Safe, {}}},
        {"spotify", {"Spotify cache",
                     "Music Spotify streamed recently AND songs you downloaded for offline listening. "
                     "Cleaning removes your offline downloads too.",
                     Risk::Review, {"spotify"}}},
        // Graphics / games
        {"mesa_shader_cache", {"Graphics shader cache (Mesa)", kMesaDescription, Risk::Caution, {}}},
        {"mesa_shader_cache_db", {"Graphics shader cache (Mesa)", kMesaDescription, Risk::Caution, {}}},
        {"radv_builtin_shaders", {"Graphics shader cache (AMD)",
                                  "Pre-compiled shaders for AMD graphics. Rebuilt automatically.",
                                  Risk::Caution, {}}},
        {"nvidia", {"Graphics shader cache (NVIDIA)",
                    "Pre-compiled graphics code from the NVIDIA driver. Games may stutter briefly afterwards.",
                    Risk::Caution, {}}},
        {"wine", {"Wine installers cache",
                  "Downloaded Wine Gecko/Mono installers. Downloaded again if a new Wine prefix needs them.",
                  Risk::Safe, {}}},
        {"winetricks", {"Winetricks downloads",
                        "Installers Winetricks downloaded (fonts, runtimes). Downloaded again when needed.",
                        Risk::Safe, {"winetricks"}}},
        {"lutris", {"Lutris cache", "Downloaded installers and banners from Lutris. Downloaded again when needed.",
                    Risk::Caution, {"lutris"}}},
        // Developer tools
        {"pip", {"Python pip download cache",
                 "Python packages pip downloaded before. Installed packages keep working; pip just "
                 "downloads again next time.",
                 Risk::Safe, {}}},
        {"uv", {"Python uv cache", "Python packages downloaded by uv. Existing environments keep working.",
                Risk::Safe, {}}},
        {"pypoetry", {"Poetry cache",
                      "Poetry's package cache — and, by default, Poetry's VIRTUAL ENVIRONMENTS for your projects. "
                      "They can be recreated with `poetry install`.",
                      Risk::Caution, {}}},
        {"go-build", {"Go build cache", "Compiled Go code. Rebuilt automatically on the next `go build`.",
                      Risk::Safe, {}}},
        {"yarn", {"Yarn package cache", "JavaScript packages Yarn downloaded. Downloaded again when needed.",
                  Risk::Safe, {}}},
        {"pnpm", {"pnpm cache", "JavaScript package metadata. Downloaded again when needed.", Risk::Safe, {}}},
        {"node-gyp", {"node-gyp headers", "Node.js headers for building native modules. Re-downloaded.",
                      Risk::Safe, {}}},
        {"electron", {"Electron downloads", "Electron runtime downloads from development tools.", Risk::Safe, {}}},
        {"typescript", {"TypeScript type cache", "Downloaded type definitions for editors.", Risk::Safe, {}}},
        {"deno", {"Deno cache", "Downloaded Deno modules. Downloaded again when needed.", Risk::Safe, {}}},
        {"composer", {"PHP Composer cache", "Downloaded PHP packages.", Risk::Safe, {}}},
        {"ccache", {"C/C++ compiler cache", "Speeds up recompiling C/C++ code. Builds are slower once.",
                    Risk::Safe, {}}},
        {"sccache", {"Compiler cache (sccache)", "Speeds up recompiling code. Builds are slower once.",
                     Risk::Safe, {}}},
        {"bazel", {"Bazel build outputs", "Build outputs and downloads of Bazel projects.", Risk::Caution, {}}},
        {"JetBrains", {"JetBrains IDE caches",
                       "Indexes and caches of IntelliJ, PyCharm, etc. The IDE re-indexes your projects "
                       "(slow the first time). Close the IDE first.",
                       Risk::Caution, {"idea", "pycharm", "clion", "webstorm", "goland", "rider"}}},
        {"vscode-cpptools", {"VS Code C++ IntelliSense cache", "Rebuilt automatically by VS Code.",
                             Risk::Safe, {}}},
        {"ms-playwright", {"Playwright test browsers",
                           "Browsers downloaded for automated web testing. Development projects that use "
                           "Playwright will need `npx playwright install` again.",
                           Risk::Review, {}}},
        {"huggingface", {"Hugging Face AI models",
                         "Downloaded AI models and datasets. They can be several GB each and take a long time "
                         "to download again.",
                         Risk::Review, {}}},
        {"torch", {"PyTorch model downloads", "Downloaded machine-learning models. Re-downloaded when needed.",
                   Risk::Review, {}}},
        {"yay", {"yay AUR build files", "Build folders from installing AUR packages. Safe to delete.",
                 Risk::Safe, {"yay"}}},
        {"paru", {"paru AUR build files", "Build folders from installing AUR packages. Safe to delete.",
                  Risk::Safe, {"paru"}}},
    };
    return caches;
}

const std::set<std::string>& skipInUserCache()
{
    static const std::set<std::string> skip = {"thumbnails"};
    return skip;
}

std::string unknownCacheDescription(const std::string& name)
{
    return "Temporary data saved by “" + name + "”. Programs put things here they can rebuild "
           "or re-download, so deleting it is usually harmless — the program may just be "
           "slower the next time it starts. Close it first.";
}

} // namespace core
