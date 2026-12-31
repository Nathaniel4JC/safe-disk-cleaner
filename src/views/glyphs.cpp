// SPDX-License-Identifier: MIT
#include "views/glyphs.h"

#include "ui/icon.h"

#include <string>
#include <utility>

namespace views {

void registerGlyphs()
{
    static bool registered = false;
    if (registered)
        return;
    registered = true;

    // 24x24 line drawings; strokes inherit these attributes.
    static constexpr std::pair<const char*, const char*> kGlyphs[] = {
        {"overview", R"(<rect x="3" y="4.5" width="18" height="6.5" rx="2"/><rect x="3" y="13" width="18" height="6.5" rx="2"/><path d="M6.5 7.75h.01M6.5 16.25h.01" stroke-width="2.4"/>)"},
        {"kernels", R"(<rect x="3" y="4" width="18" height="12" rx="2"/><path d="M8 20h8M12 16v4"/>)"},
        {"package-cache", R"(<path d="M3.5 7a2 2 0 0 1 2-2h4l2 2h7a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z"/><path d="M12 10v5M9.5 13L12 15.5l2.5-2.5"/>)"},
        {"unused-packages", R"(<path d="M12 3l8 4.5v9L12 21l-8-4.5v-9z"/><path d="M4 7.5l8 4.5 8-4.5M12 12v9"/>)"},
        {"snaps", R"(<path d="M20 12a8 8 0 1 1-2.3-5.6M20 4.5V9h-4.5"/><path d="M12 8v4l2.5 1.5"/>)"},
        {"flatpak", R"(<path d="M10 3.5a2 2 0 0 1 4 0V5h3a1.5 1.5 0 0 1 1.5 1.5v3H20a2 2 0 0 1 0 4h-1.5v3A1.5 1.5 0 0 1 17 18h-3v1.5a2 2 0 0 1-4 0V18H7a1.5 1.5 0 0 1-1.5-1.5v-3H4a2 2 0 0 1 0-4h1.5v-3A1.5 1.5 0 0 1 7 5h3z"/>)"},
        {"journal", R"(<path d="M6 3h8l4 4v14H6z"/><path d="M14 3v4h4M9 12h6M9 16h6"/>)"},
        {"crashes", R"(<path d="M12 3.8l9.2 16H2.8z"/><path d="M12 9.5v4.5M12 17h.01" stroke-width="2"/>)"},
        {"rotated-logs", R"(<path d="M6 3h8l4 4v14H6z"/><path d="M14 3v4h4M9 11h6M9 15h4"/>)"},
        {"thumbnails", R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2.5"/><circle cx="9" cy="9.5" r="1.6"/><path d="M4 17l4.5-4.5 3.5 3.5 3-2.5 5 4.5"/>)"},
        {"user-cache", R"(<path d="M3.5 7a2 2 0 0 1 2-2h4l2 2h7a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z"/><path d="M8 12h8M8 15.5h5"/>)"},
        {"app-caches", R"(<rect x="3.5" y="4.5" width="17" height="15" rx="2.5"/><path d="M3.5 9h17M7 6.75h.01M9.5 6.75h.01" stroke-width="2"/>)"},
        {"trash", R"(<path d="M4 7h16M9 7V4.5h6V7M6.5 7l1 13h9l1-13M10 11v6M14 11v6"/>)"},
        {"refresh", R"(<path d="M20 12a8 8 0 1 1-2.34-5.66M20 4.5V9h-4.5"/>)"},
        {"about", R"(<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M12 8h.01" stroke-width="2"/>)"},
        {"back", R"(<path d="M14.5 5.5L8 12l6.5 6.5"/>)"},
        {"chevron-right", R"(<path d="M9 5.5l6.5 6.5L9 18.5"/>)"},
        {"lock", R"(<rect x="5" y="10.5" width="14" height="9.5" rx="2"/><path d="M8 10.5V8a4 4 0 0 1 8 0v2.5"/>)"},
        {"warning", R"(<path d="M12 3.8l9.2 16H2.8z"/><path d="M12 9.5v4.5M12 17h.01" stroke-width="2"/>)"},
        {"info", R"(<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M12 8h.01" stroke-width="2"/>)"},
        {"shield", R"(<path d="M12 3l7 3v5c0 4.5-3 8-7 10-4-2-7-5.5-7-10V6z"/><path d="M8.5 12l2.5 2.5 4.5-5"/>)"},
        {"search", R"(<circle cx="10.5" cy="10.5" r="6"/><path d="M15 15l5 5"/>)"},
        {"check", R"(<path d="M5 12.5l4.2 4.2L19 7"/>)"},
    };
    for (const auto& [name, body] : kGlyphs) {
        cutefish::ui::Icon::registerGlyph(
                std::string("sdc-") + name,
                std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">)")
                        + body + "</svg>");
    }
}

} // namespace views
