// SPDX-License-Identifier: MIT
#include "views/mainwindow.h"

#include "views/glyphs.h"
#include "views/widgets.h"

#include "core/cache_info.h"
#include "core/policy.h"
#include "version.h"

#include "base/event_loop.h"
#include "ui/about_dialog.h"
#include "ui/application.h"
#include "ui/button.h"
#include "ui/color_id.h"
#include "ui/color_provider.h"
#include "ui/combo_box.h"
#include "ui/dialog_window.h"
#include "ui/header_backdrop.h"
#include "ui/header_button.h"
#include "ui/header_button_group.h"
#include "ui/icon.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/menu.h"
#include "ui/navigation_buttons.h"
#include "ui/painter.h"
#include "ui/path.h"
#include "ui/progress_bar.h"
#include "ui/scroll_bar.h"
#include "ui/scroll_view.h"
#include "ui/sidebar_divider.h"
#include "ui/text_area.h"
#include "ui/theme.h"
#include "ui/toast.h"
#include "ui/window.h"
#include "ui/window_header.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <unistd.h>
#include <vector>

using namespace cutefish;
using namespace cutefish::ui;
using cutefish::base::json::Value;

namespace views {
namespace {

// Metrics follow the Cutefish toolkit applications (Settings, Files).
constexpr double kHeaderHeight = 40;
constexpr double kContentMax = 860;
constexpr double kSidebarMin = 204;
constexpr double kSidebarDefault = 228;
constexpr double kSidebarMax = 300;
constexpr double kSidebarMargin = 10;
constexpr double kSidebarRowHeight = 34;
constexpr double kSidebarRowSpacing = 2;
constexpr double kSidebarGroupGap = 12;
constexpr double kSidebarCaptionHeight = 20;
constexpr double kSidebarIconTile = 24;
constexpr double kCategoryRowHeight = 64;
constexpr double kDiskRowHeight = 56;
constexpr double kFloatingBarHeight = 56;
constexpr double kFloatingBarMargin = 16;
constexpr double kPageTopMargin = 12;

double centeredStart(double parent, double child)
{
    return std::round((parent - child) / 2.0);
}

double sidebarFontSize()
{
    // The sidebar text one point below the theme's body size, as Settings.
    return std::max(Theme::current().fontPointSize - 1.0, 1.0) * 4.0 / 3.0;
}

Color sidebarColorFor(const std::string& key)
{
    static const std::map<std::string, uint32_t> colors = {
        {"overview", 0x1A76FF},         {"kernels", 0x5E6AD2},        {"package-cache", 0x34B4A7},
        {"unused-packages", 0xFEA042},  {"snaps", 0x8266FF},          {"flatpak", 0xCA64AC},
        {"journal", 0x418CFF},          {"crashes", 0xFF5C6D},        {"rotated-logs", 0xFE8433},
        {"thumbnails", 0x2EC347},       {"user-cache", 0x03B4CB},     {"app-caches", 0x8585FC},
        {"trash", 0x4F596B},
    };
    const auto it = colors.find(key);
    return Color::rgb(it == colors.end() ? 0x1A76FF : it->second);
}

double pageBottomInset()
{
    return kFloatingBarHeight + 2 * kFloatingBarMargin + 8;
}

Color separatorColor()
{
    return ColorRecipe(ColorId::Separator).resolve();
}

std::string plural(size_t count, const std::string& singular, const std::string& pluralForm)
{
    return std::to_string(count) + " " + (count == 1 ? singular : pluralForm);
}

Label* wrappedLabel(View* parent, const std::string& text, double size = 0, int weight = 0, double alpha = 0.8,
                    Label::TextAlignment align = Label::TextAlignment::Left)
{
    Label* label = addLabel(parent, size, weight);
    label->setText(text);
    label->setWrap(true);
    label->setWrapAnywhere(true);
    label->setColor(textAlpha(alpha));
    label->setTextAlignment(align);
    return label;
}

// A small custom-painted usage bar.
class Bar : public View
{
public:
    explicit Bar(double fraction = 0)
        : m_fraction(std::clamp(fraction, 0.0, 1.0))
    {
    }

    void setFraction(double fraction)
    {
        m_fraction = std::clamp(fraction, 0.0, 1.0);
        requestPaint();
    }

    void setColor(Color color)
    {
        m_color = color;
        requestPaint();
    }

    SizeF sizeHint() const override { return {100, 6}; }

protected:
    void paint(Painter& painter) override
    {
        const double h = geometry().height;
        const double w = geometry().width;
        painter.fillRoundedRect(localRect(), h / 2, textColor(0.10));
        if (m_fraction > 0)
            painter.fillRoundedRect({0, 0, w * m_fraction, h}, h / 2, m_color.value_or(Theme::current().highlight));
    }

private:
    double m_fraction;
    std::optional<Color> m_color;
};

class RiskDot : public View
{
public:
    explicit RiskDot(std::optional<core::Risk> risk = std::nullopt)
        : m_risk(risk)
    {
        setVisible(risk.has_value());
        setSize(8);
    }

    void setRisk(std::optional<core::Risk> risk)
    {
        m_risk = risk;
        setVisible(risk.has_value());
        requestPaint();
    }

    SizeF sizeHint() const override { return {m_size, m_size}; }

protected:
    void paint(Painter& painter) override
    {
        if (m_risk)
            painter.fillEllipse(localRect(), riskColor(*m_risk));
    }

private:
    void setSize(double size) { m_size = size; }
    std::optional<core::Risk> m_risk;
    double m_size = 8;
};

// ---------------------------------------------------------------------------
// Rows for the Overview page
// ---------------------------------------------------------------------------

class OvCategoryRow : public View
{
public:
    OvCategoryRow(MainWindow& owner, const std::string& categoryId, bool separator, double biggest)
        : m_owner(owner)
        , m_categoryId(categoryId)
        , m_biggest(biggest)
        , m_separator(separator)
        , m_icon(addChild<Icon>("sdc-" + categoryId, 20))
        , m_title(addLabel(this, 14, 500))
        , m_subtitle(addLabel(this, 11.5))
        , m_size(addLabel(this, 13, 600))
        , m_chevron(addChild<Icon>("sdc-chevron-right", 16))
        , m_bar(addChild<Bar>())
    {
        setName("overview-" + categoryId);
        setCursorShape(CursorShape::Pointer);
        m_icon->setColor(textAlpha(0.72));
        m_title->setElide(Label::Elide::Right);
        m_subtitle->setElide(Label::Elide::Right);
        m_subtitle->setColor(textAlpha(0.55));
        m_size->setTextAlignment(Label::TextAlignment::Right);
        m_size->setFontFeatures({{"tnum", 1}});
        m_chevron->setColor(textAlpha(0.35));
        if (const core::Category* cat = m_owner.category(m_categoryId)) {
            m_title->setText(cat->title);
            m_size->setText(core::humanSize(cat->total()));
            m_bar->setFraction(m_biggest > 0 ? double(cat->total()) / double(m_biggest) : 0.0);
        }
        sync();
    }

    void sync()
    {
        const core::Category* cat = m_owner.category(m_categoryId);
        if (!cat)
            return;
        const auto [chosen, total] = m_owner.selectionState(*cat);
        m_checked = total > 0 && chosen == total;
        m_partial = chosen > 0 && chosen < total;
        m_subtitle->setText(std::string(core::riskLabel(cat->risk)) + " · " + m_owner.selectionWord(*cat));
        requestPaint();
    }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double right = w - 14;
        m_chevron->setGeometry({right - 16, centeredStart(geometry().height, 16), 16, 16});
        const double sizeX = right - 16 - 8 - 92;
        const double barW = 96;
        const double barX = sizeX - 12 - barW;
        m_icon->setGeometry({46, centeredStart(geometry().height, 20), 20, 20});
        const double textX = 76;
        const bool enoughForBar = barX > textX + 180;
        m_bar->setVisible(enoughForBar);
        const double textRight = enoughForBar ? barX - 14 : sizeX - 12;
        const double textW = std::max(60.0, textRight - textX);
        m_title->setGeometry({textX, 12, textW, std::ceil(m_title->sizeHint().height)});
        m_subtitle->setGeometry({textX, 33, textW, std::ceil(m_subtitle->sizeHint().height)});
        placeLabel(m_size, sizeX, 0, 92, geometry().height);
        if (enoughForBar)
            m_bar->setGeometry({barX, centeredStart(geometry().height, 6), barW, 6});
    }

    void paint(Painter& painter) override
    {
        const RectF rect = localRect();
        if (m_hovered)
            painter.fillRoundedRect({2, 3, rect.width - 4, rect.height - 6}, Theme::current().smallRadius,
                                    textColor(0.05));
        if (m_separator)
            painter.drawHorizontalLine(16, rect.height - 1, rect.width - 32, separatorColor());
        paintCheckbox(painter, {16, centeredStart(rect.height, 20), 20, 20}, m_checked, m_partial, true);
        if (hasVisibleFocus())
            painter.strokeRoundedRect({2, 3, rect.width - 4, rect.height - 6}, Theme::current().smallRadius,
                                      Theme::current().highlight, 2);
    }

    bool acceptsPointer() const override { return true; }
    bool acceptsFocus() const override { return true; }

    void pointerEnter() override
    {
        m_hovered = true;
        requestPaint();
    }

    void pointerLeave() override
    {
        m_hovered = false;
        m_pressed = false;
        requestPaint();
    }

    void pointerPress(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left)
            return;
        m_pressed = true;
        requestPaint();
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left || !m_pressed)
            return;
        m_pressed = false;
        requestPaint();
        if (!localRect().contains(event.position))
            return;
        if (event.position.x < 52)
            m_owner.toggleCategory(m_categoryId, !m_checked);
        else
            m_owner.showPage(m_categoryId);
    }

    bool keyPress(const KeyEvent& event) override
    {
        if (event.key == key::Return) {
            m_owner.showPage(m_categoryId);
            return true;
        }
        if (event.key == key::Space) {
            m_owner.toggleCategory(m_categoryId, !m_checked);
            return true;
        }
        return false;
    }

private:
    MainWindow& m_owner;
    std::string m_categoryId;
    double m_biggest;
    bool m_checked = false;
    bool m_partial = false;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_separator;
    Icon* m_icon;
    Label* m_title;
    Label* m_subtitle;
    Label* m_size;
    Icon* m_chevron;
    Bar* m_bar;
};

class DiskRow : public View
{
public:
    DiskRow(const core::FileSystem& fs, bool separator)
        : m_separator(separator)
        , m_name(addLabel(this, 13.5, 500))
        , m_subtitle(addLabel(this, 11.5))
        , m_percent(addLabel(this, 12.5, 600))
        , m_bar(addChild<Bar>())
    {
        setName("disk-" + fs.mountpoint);
        std::string name = fs.mountpoint;
        if (fs.mountpoint == "/")
            name = "System ( / )";
        else if (fs.mountpoint == "/home")
            name = "Home ( /home )";
        else if (fs.mountpoint == "/boot")
            name = "Boot ( /boot )";
        else if (fs.mountpoint == "/boot/efi")
            name = "EFI ( /boot/efi )";
        m_name->setText(name);
        m_name->setElide(Label::Elide::Right);
        m_subtitle->setText(core::humanSize(fs.used) + " used of " + core::humanSize(fs.total) + " · "
                            + core::humanSize(fs.free) + " free");
        m_subtitle->setColor(textAlpha(0.55));
        m_subtitle->setElide(Label::Elide::Right);
        m_percent->setText(std::to_string(int(fs.fraction() * 100)) + "%");
        m_percent->setTextAlignment(Label::TextAlignment::Right);
        m_percent->setFontFeatures({{"tnum", 1}});
        m_bar->setFraction(fs.fraction());
        if (fs.fraction() >= 0.92)
            m_bar->setColor(accent::red);
        else if (fs.fraction() >= 0.80)
            m_bar->setColor(accent::orange);
    }

protected:
    void layout() override
    {
        const double w = geometry().width;
        m_percent->setGeometry({w - 16 - 48, centeredStart(geometry().height, std::ceil(m_percent->sizeHint().height)),
                                48, std::ceil(m_percent->sizeHint().height)});
        const double barW = 160;
        const double barX = w - 16 - 48 - 14 - barW;
        const bool enough = barX > 220;
        m_bar->setVisible(enough);
        if (enough)
            m_bar->setGeometry({barX, centeredStart(geometry().height, 6), barW, 6});
        const double textW = std::max(60.0, (enough ? barX - 14 : w - 16 - 48 - 14) - 16);
        placeLabel(m_name, 16, 7, textW, 22);
        placeLabel(m_subtitle, 16, 28, textW, 18);
    }

    void paint(Painter& painter) override
    {
        if (m_separator)
            painter.drawHorizontalLine(16, geometry().height - 1, geometry().width - 32, separatorColor());
    }

private:
    bool m_separator;
    Label* m_name;
    Label* m_subtitle;
    Label* m_percent;
    Bar* m_bar;
};

struct LegendItem
{
    core::Risk risk;
    const char* label;
    const char* meaning;
};

const LegendItem kLegend[] = {
    {core::Risk::Safe, "Safe",
     "Nothing you need is lost. The system recreates or re-downloads it if it is ever needed again."},
    {core::Risk::Caution, "Usually safe",
     "Nothing personal is lost, but something will be slower or need re-downloading the next time."},
    {core::Risk::Review, "Review first",
     "Could contain something you still want. Look through the list before cleaning."},
};

// ---------------------------------------------------------------------------
// Item row inside a category page
// ---------------------------------------------------------------------------

class ItemRow : public View
{
public:
    ItemRow(MainWindow& owner, const std::string& categoryId, const std::string& itemId, bool showBadge,
            bool separator)
        : m_owner(owner)
        , m_categoryId(categoryId)
        , m_itemId(itemId)
        , m_separator(separator)
        , m_title(addLabel(this, 13.5, 500))
        , m_subtitle(addLabel(this, 12))
        , m_note(addLabel(this, 12))
        , m_size(addLabel(this, 12.5, 600))
        , m_badge(showBadge ? addChild<RiskBadge>(owner.item(categoryId, itemId)->risk) : nullptr)
    {
        setName("item-" + categoryId + "-" + itemId);
        setCursorShape(CursorShape::Pointer);
        m_title->setElide(Label::Elide::Right);
        m_title->setText(owner.item(categoryId, itemId)->title);
        m_subtitle->setWrap(true);
        m_subtitle->setWrapAnywhere(true);
        m_subtitle->setColor(textAlpha(0.58));
        m_note->setWrap(true);
        m_note->setWrapAnywhere(true);
        m_note->setColor(ColorRecipe(accent::orange));
        m_size->setTextAlignment(Label::TextAlignment::Right);
        m_size->setFontFeatures({{"tnum", 1}});
        const core::Item* item = owner.item(categoryId, itemId);
        if (item && !item->choices.empty()) {
            std::vector<std::string> labels;
            for (const core::Choice& choice : item->choices)
                labels.push_back(choice.label);
            m_combo = addChild<ComboBox>(std::move(labels));
            m_combo->setName("choice-" + categoryId + "-" + itemId);
            m_combo->onActivated = [this](int index) {
                m_owner.setChoice(key(), index);
                sync();
            };
        }
        sync();
    }

    std::string key() const { return m_categoryId + "/" + m_itemId; }

    double textWidth(double width) const
    {
        const core::Item* item = m_owner.item(m_categoryId, m_itemId);
        double reserved = 16 + 92 + 10;
        if (item && !item->choices.empty())
            reserved += 190 + 8;
        if (m_badge)
            reserved += std::ceil(m_badge->sizeHint().width) + 8;
        return std::max(80.0, width - reserved - 48 - 10);
    }

    double rowHeight(double width) const
    {
        const core::Item* item = m_owner.item(m_categoryId, m_itemId);
        const double textW = textWidth(width);
        const double titleH = std::ceil(m_title->sizeHint().height);
        double subtitleH = 0;
        if (item && !item->subtitle.empty())
            subtitleH = labelHeight(m_subtitle, textW);
        double noteH = 0;
        if (item && !item->note.empty())
            noteH = labelHeight(m_note, textW);
        return 11 + titleH + (subtitleH > 0 ? 3 + subtitleH : 0) + (noteH > 0 ? 3 + noteH : 0) + 13;
    }

    void sync()
    {
        const core::Item* item = m_owner.item(m_categoryId, m_itemId);
        if (!item)
            return;
        const auto selectedIt = m_owner.selected().find(key());
        m_checked = selectedIt != m_owner.selected().end() && selectedIt->second;
        m_blocked = item->blocked;
        m_subtitle->setText(item->subtitle);
        m_subtitle->setVisible(!item->subtitle.empty());
        m_note->setText(item->note.empty() ? std::string() : "⚠ " + item->note);
        m_note->setVisible(!item->note.empty());
        m_size->setText(core::humanSize(item->chosenSize(m_owner.choiceFor(key(), *item))));
        if (m_combo) {
            const int index = m_owner.choiceFor(key(), *item);
            if (m_combo->currentIndex() != index)
                m_combo->setCurrentIndex(index);
        }
        setCursorShape(m_blocked ? CursorShape::Default : CursorShape::Pointer);
        requestPaint();
    }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const core::Item* item = m_owner.item(m_categoryId, m_itemId);
        if (!item)
            return;
        double x = w - 16;
        const double sizeH = std::ceil(m_size->sizeHint().height);
        m_size->setGeometry({x - 92, centeredStart(geometry().height, sizeH), 92, sizeH});
        x -= 92 + 10;
        if (m_combo) {
            const double h = std::ceil(m_combo->sizeHint().height);
            const double cw = 190;
            m_combo->setGeometry({x - cw, centeredStart(geometry().height, h), cw, h});
            x -= cw + 8;
        }
        if (m_badge) {
            const SizeF badge = m_badge->sizeHint();
            m_badge->setGeometry({x - badge.width, centeredStart(geometry().height, badge.height), badge.width,
                                  badge.height});
            x -= badge.width + 8;
        }
        const double textX = 48;
        const double textW = std::max(80.0, x - 10 - textX);
        double y = 11;
        const double titleH = std::ceil(m_title->sizeHint().height);
        m_title->setGeometry({textX, y, textW, titleH});
        y += titleH;
        if (!item->subtitle.empty()) {
            const double h = labelHeight(m_subtitle, textW);
            m_subtitle->setGeometry({textX, y + 3, textW, h});
            y += 3 + h;
        }
        if (!item->note.empty()) {
            const double h = labelHeight(m_note, textW);
            m_note->setGeometry({textX, y + 3, textW, h});
        }
    }

    void paint(Painter& painter) override
    {
        const RectF rect = localRect();
        if (m_hovered && !m_blocked)
            painter.fillRoundedRect({2, 3, rect.width - 4, rect.height - 6}, Theme::current().smallRadius,
                                    textColor(0.045));
        if (m_separator)
            painter.drawHorizontalLine(16, rect.height - 1, rect.width - 32, separatorColor());
        paintCheckbox(painter, {16, centeredStart(rect.height, 20), 20, 20}, m_checked, false,
                      !m_blocked && isEnabled());
        if (hasVisibleFocus())
            painter.strokeRoundedRect({2, 3, rect.width - 4, rect.height - 6}, Theme::current().smallRadius,
                                      Theme::current().highlight, 2);
    }

    bool acceptsPointer() const override { return true; }
    bool acceptsFocus() const override { return true; }

    void pointerEnter() override
    {
        m_hovered = true;
        requestPaint();
    }

    void pointerLeave() override
    {
        m_hovered = false;
        m_pressed = false;
        requestPaint();
    }

    void pointerPress(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left || m_blocked)
            return;
        m_pressed = true;
        requestPaint();
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left || !m_pressed)
            return;
        m_pressed = false;
        requestPaint();
        if (m_blocked || !localRect().contains(event.position))
            return;
        m_owner.setSelected(key(), !m_checked);
    }

    bool keyPress(const KeyEvent& event) override
    {
        if ((event.key == key::Space || event.key == key::Return) && !m_blocked) {
            m_owner.setSelected(key(), !m_checked);
            return true;
        }
        return false;
    }

private:
    MainWindow& m_owner;
    std::string m_categoryId;
    std::string m_itemId;
    bool m_separator;
    bool m_checked = false;
    bool m_blocked = false;
    bool m_hovered = false;
    bool m_pressed = false;
    Label* m_title;
    Label* m_subtitle;
    Label* m_note;
    Label* m_size;
    RiskBadge* m_badge;
    ComboBox* m_combo = nullptr;
};

// A "keep it from growing" row with a choice and an Apply button.
class SettingRow : public View
{
public:
    SettingRow(MainWindow& owner, const std::string& categoryId, const core::Setting& setting, bool separator)
        : m_owner(owner)
        , m_categoryId(categoryId)
        , m_settingId(setting.id)
        , m_separator(separator)
        , m_title(addLabel(this, 13.5, 500))
        , m_subtitle(addLabel(this, 11.5))
        , m_apply(addChild<Button>("Apply"))
    {
        std::vector<std::string> labels;
        for (const auto& [label, value] : setting.choices) {
            labels.push_back(label);
            m_values.push_back(value);
        }
        m_combo = addChild<ComboBox>(std::move(labels));
        m_combo->setName("setting-combo-" + setting.id);
        m_combo->setToolTip("Current: "
                            + (setting.current.empty() ? std::string("not set by this app") : setting.current));
        int current = 0;
        for (size_t i = 0; i < m_values.size(); ++i) {
            if (m_values[i] == setting.current)
                current = int(i);
        }
        m_combo->setCurrentIndex(current);
        m_title->setText(setting.title);
        m_subtitle->setText(setting.subtitle);
        m_title->setElide(Label::Elide::Right);
        m_subtitle->setElide(Label::Elide::Right);
        m_subtitle->setColor(textAlpha(0.55));
        m_apply->setName("apply-" + setting.id);
        setName("setting-" + setting.id);
        m_apply->onClicked = [this] {
            if (m_apply->isEnabled() && m_combo->currentIndex() >= 0)
                m_owner.applySetting(m_categoryId, m_settingId, m_values[size_t(m_combo->currentIndex())]);
        };
        setEnabled(true);
    }

    void setApplyEnabled(bool enabled) { m_apply->setEnabled(enabled); }
    void setControlsEnabled(bool enabled)
    {
        m_combo->setEnabled(enabled);
        m_apply->setEnabled(enabled);
    }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const SizeF applySize = m_apply->sizeHint();
        const double applyW = std::max(76.0, std::ceil(applySize.width));
        const double applyH = std::ceil(applySize.height);
        const double ax = w - 16 - applyW;
        m_apply->setGeometry({ax, centeredStart(geometry().height, applyH), applyW, applyH});
        const double comboW = 190;
        const double comboH = std::ceil(m_combo->sizeHint().height);
        const double cx = ax - 10 - comboW;
        m_combo->setGeometry({cx, centeredStart(geometry().height, comboH), comboW, comboH});
        const double textW = std::max(80.0, cx - 12 - 16);
        placeLabel(m_title, 16, 11, textW, 22);
        placeLabel(m_subtitle, 16, 34, textW, 18);
    }

    void paint(Painter& painter) override
    {
        if (m_separator)
            painter.drawHorizontalLine(16, geometry().height - 1, geometry().width - 32, separatorColor());
    }

private:
    MainWindow& m_owner;
    std::string m_categoryId;
    std::string m_settingId;
    bool m_separator;
    Label* m_title;
    Label* m_subtitle;
    ComboBox* m_combo;
    Button* m_apply;
    std::vector<std::string> m_values;
};

// ---------------------------------------------------------------------------
// Dialog contents
// ---------------------------------------------------------------------------

class ConfirmContent : public View
{
public:
    ConfirmContent(MainWindow& owner, const core::Plan& plan, std::function<void()> onClean,
                   std::function<void()> onCancel)
        : m_onClean(std::move(onClean))
        , m_onCancel(std::move(onCancel))
        , m_title(wrappedLabel(this, "Free about " + core::humanSize(plan.size()) + "?", 19, 700, 1.0))
        , m_body(wrappedLabel(this, bodyText(plan), 13, 400, 0.85))
        , m_commandsHeading(addLabel(this, 12.5, 600))
        , m_commands(addChild<TextArea>())
        , m_cancel(addChild<DialogButton>("Cancel"))
        , m_clean(addChild<DialogButton>("Clean", true))
    {
        setName("confirm-content");
        m_title->setWrapAnywhere(false);
        m_commandsHeading->setText("Exact commands (nothing else will run)");
        m_commandsHeading->setColor(textAlpha(0.55));
        m_commands->setReadOnly(true);
        m_commands->setWrapMode(TextArea::WrapMode::WrapAnywhere);
        m_commands->setFont("monospace", 12, 400);
        m_commands->setPadding({10, 8, 10, 8});
        m_commands->setText(joinLines(plan.preview(), "\n"));
        m_commands->setName("confirm-commands");
        m_clean->setDestructive(true);
        m_clean->setName("confirm-clean");
        m_cancel->setName("confirm-cancel");
        m_clean->onClicked = [this] {
            if (m_onClean)
                m_onClean();
        };
        m_cancel->onClicked = [this] {
            if (m_onCancel)
                m_onCancel();
        };
        (void)owner;
    }

    SizeF sizeHint() const override { return {520, heightForWidth(520)}; }
    double heightForWidth(double width) const override
    {
        const double bodyW = std::max(200.0, width);
        const double titleH = labelHeight(m_title, bodyW);
        const double bodyH = labelHeight(m_body, bodyW);
        const double commandH = commandsHeight();
        return titleH + 10 + bodyH + 18 + std::ceil(m_commandsHeading->sizeHint().height) + 8 + commandH + 20
                + std::ceil(m_clean->sizeHint().height);
    }

    DialogButton* cleanButton() const { return m_clean; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double bodyW = std::max(200.0, w);
        double y = 0;
        const double titleH = labelHeight(m_title, bodyW);
        m_title->setGeometry({0, y, bodyW, titleH});
        y += titleH + 10;
        const double bodyH = labelHeight(m_body, bodyW);
        m_body->setGeometry({0, y, bodyW, bodyH});
        y += bodyH + 18;
        const double headingH = std::ceil(m_commandsHeading->sizeHint().height);
        m_commandsHeading->setGeometry({0, y, bodyW, headingH});
        y += headingH + 8;
        const double commandH = commandsHeight();
        m_commands->setGeometry({0, y, bodyW, commandH});
        y += commandH + 20;
        const double buttonH = std::ceil(m_clean->sizeHint().height);
        const double cleanW = std::ceil(m_clean->sizeHint().width);
        const double cancelW = std::ceil(m_cancel->sizeHint().width);
        m_clean->setGeometry({w - cleanW, y, cleanW, buttonH});
        m_cancel->setGeometry({w - cleanW - 10 - cancelW, y, cancelW, buttonH});
    }

private:
    static std::string joinLines(const std::vector<std::string>& lines, const std::string& sep)
    {
        std::string out;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i)
                out += sep;
            out += lines[i];
        }
        return out;
    }

    static std::string bodyText(const core::Plan& plan)
    {
        std::vector<std::string> order;
        std::map<std::string, std::pair<int, uint64_t>> groups;
        for (const core::PlanEntry& entry : plan.entries) {
            if (!groups.count(entry.category))
                order.push_back(entry.category);
            groups[entry.category].first += 1;
            groups[entry.category].second += entry.size;
        }
        std::string body;
        for (const std::string& name : order) {
            const auto& [count, size] = groups[name];
            if (!body.empty())
                body += "\n";
            body += "• " + name + ": " + plural(size_t(count), "item", "items") + " (" + core::humanSize(size) + ")";
        }
        body += "\n\nThis can't be undone.";
        if (plan.needsAdmin())
            body += " You'll be asked for your password once.";
        return body;
    }

    double commandsHeight() const
    {
        const auto& text = m_commands->text();
        size_t lines = 1;
        for (char c : text) {
            if (c == '\n')
                ++lines;
        }
        return std::clamp(double(lines) * 18.0 + 18.0, 54.0, 190.0);
    }

    std::function<void()> m_onClean;
    std::function<void()> m_onCancel;
    Label* m_title;
    Label* m_body;
    Label* m_commandsHeading;
    TextArea* m_commands;
    DialogButton* m_cancel;
    DialogButton* m_clean;
};

class ProgressContent : public View
{
public:
    ProgressContent(std::function<void()> onClose)
        : m_onClose(std::move(onClose))
        , m_busy(addChild<BusyIndicator>())
        , m_status(wrappedLabel(this, "Cleaning…", 15, 600, 0.90))
        , m_log(addChild<TextArea>())
        , m_close(addChild<DialogButton>("Close", true))
    {
        setName("progress-content");
        m_busy->setName("progress-busy");
        m_status->setName("progress-status");
        m_status->setWrapAnywhere(false);
        m_log->setName("progress-log");
        m_log->setReadOnly(true);
        m_log->setWrapMode(TextArea::WrapMode::WordWrap);
        m_log->setFont("monospace", 12, 400);
        m_log->setPadding({12, 10, 12, 10});
        m_close->setName("progress-close");
        m_close->setEnabled(false);
        m_close->onClicked = [this] {
            if (m_onClose)
                m_onClose();
        };
    }

    void append(const std::string& line)
    {
        m_logText += line + "\n";
        m_log->setText(m_logText);
        m_log->setCursorPosition(m_logText.size());
    }

    void finish(uint64_t freed, const std::vector<std::string>& errors)
    {
        m_busy->setRunning(false);
        m_busy->setVisible(false);
        if (!errors.empty()) {
            m_status->setText("Freed " + core::humanSize(freed) + " — " + std::to_string(errors.size())
                              + " thing(s) were skipped, see below");
            append("");
            for (const std::string& error : errors)
                append("✗ " + error);
        } else {
            m_status->setText("Done — freed " + core::humanSize(freed));
        }
        append("");
        append("Free space grew by " + core::humanSize(freed) + " (measured on your disks).");
        m_close->setEnabled(true);
        requestLayout();
    }

    SizeF sizeHint() const override { return {560, 430}; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double h = geometry().height;
        const double buttonH = std::ceil(m_close->sizeHint().height);
        const double buttonW = std::max(84.0, std::ceil(m_close->sizeHint().width));
        const double statusH = labelHeight(m_status, std::max(100.0, w - 34));
        const double topH = std::max(22.0, statusH);
        m_busy->setGeometry({0, std::round((topH - 22) / 2), 22, 22});
        m_status->setGeometry({34, std::round((topH - statusH) / 2), std::max(100.0, w - 34), statusH});
        const double logTop = topH + 12;
        const double logH = std::max(120.0, h - logTop - 14 - buttonH);
        m_log->setGeometry({0, logTop, w, logH});
        m_close->setGeometry({w - buttonW, h - buttonH, buttonW, buttonH});
    }

private:
    std::function<void()> m_onClose;
    BusyIndicator* m_busy;
    Label* m_status;
    TextArea* m_log;
    DialogButton* m_close;
    std::string m_logText;
};

// The frosted full-height sidebar background, painted like the Cutefish
// Settings sidebar and Files sidebar.
class SidebarBackdrop : public View
{
public:
    SidebarBackdrop() { setName("sidebar-backdrop"); }

protected:
    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        const Color base = theme.darkMode ? theme.background.lighter(1.5) : theme.background.darker(1.05);
        painter.fillRect(localRect(), base.withAlpha(0.7));

        // The header backdrop's hairline down the edge, as in Settings and Files.
        const double scale = painter.scale();
        const double devicePixels = std::max(1.0, std::round(0.5 * scale));
        const double lineWidth = devicePixels / scale;
        const Color separator = ColorRecipe(ColorId::HeaderSeparator).resolve();
        painter.drawRoundedRect({geometry().width - lineWidth, 0, lineWidth, geometry().height}, {0},
                                separator.withAlpha(separator.a / 255.0 * 0.5 * scale / devicePixels));
    }
};

// The page viewport: opaque content background and scroll bars that clear the
// floating header and the floating bar, as the Settings pages do.
class PageScrollView : public ScrollView
{
public:
    PageScrollView()
    {
        setVerticalBarPolicy(BarPolicy::AsNeeded);
        setVerticalBarPadding(kHeaderHeight + ScrollBar::inset,
                              kFloatingBarHeight + 2 * kFloatingBarMargin + ScrollBar::inset);
        setBottomCornerRadius(Theme::current().windowRadius);
    }

protected:
    void paint(Painter& painter) override
    {
        painter.fillRect(localRect(), Theme::current().background);
    }
};

// The glass bar floating over the bottom of the main content area.
class FloatingBar : public View
{
public:
    static constexpr double kRadius = 20;
    static constexpr double kShadowSigma = 5;
    static constexpr double kBackdropBlur = 8;
    static constexpr double kBackdropSaturation = 2.0;
    static constexpr double kTintAlpha = 0.6;

    FloatingBar()
        : selectionLabel(addLabel(this, 13))
        , cleanButton(addChild<DialogButton>("Clean Selected…", true))
    {
        setName("floating-bar");
        setLayered(true);
        selectionLabel->setName("selection-label");
        selectionLabel->setColor(textAlpha(0.75));
        selectionLabel->setElide(Label::Elide::Right);
        cleanButton->setName("clean-button");
        cleanButton->setToolTip("Review and clean the selected items");
    }

    Label* selectionLabel;
    DialogButton* cleanButton;

protected:
    void layout() override
    {
        if (geometry().width > 0 && geometry().height > 0)
            setBackdrop({{localRect(), kRadius}}, kBackdropBlur, kBackdropSaturation);
        const double w = geometry().width;
        const double h = geometry().height;
        const SizeF button = cleanButton->sizeHint();
        const double buttonH = std::ceil(button.height);
        const double buttonW = std::max(120.0, std::ceil(button.width));
        const double buttonX = w - 11 - buttonW;
        cleanButton->setGeometry({buttonX, centeredStart(h, buttonH), buttonW, buttonH});
        placeLabel(selectionLabel, 22, 0, std::max(0.0, buttonX - 22 - 12), h);
    }

    void paint(Painter& painter) override
    {
        const Theme& theme = Theme::current();
        // The same glass as Cutefish's floating player bar: a popup tint over
        // the view's blurred backdrop, with a shadow and a hairline edge.
        const Color tint = (theme.darkMode ? Color::rgb(0x2B2B30) : Color::rgb(0xFFFFFF)).withAlpha(kTintAlpha);
        painter.drawShadow(localRect(), kRadius, kShadowSigma, color(ColorId::ToastShadow), {0, 1});
        painter.drawRoundedRect(localRect(), {kRadius, 0, Corners::Circular}, tint, 1, color(ColorId::HeaderSeparator));
    }

    RectF visualRect() const override
    {
        const double reach = Painter::shadowReach(kShadowSigma);
        return localRect().adjusted(-reach, -reach, reach, reach);
    }
};

} // namespace

// ===========================================================================
// Header content: refresh / about in the sidebar area, back + page title in
// the content area.
// ===========================================================================

class MainWindow::HeaderContent : public View
{
public:
    explicit HeaderContent(MainWindow* owner)
        : m_owner(owner)
        , refreshPlate(addChild<HeaderButtonGroup>())
        , navigation(addChild<NavigationButtons>())
        , title(addLabel(this, 13, 600))
    {
        refreshPlate->setName("refresh-plate");
        refresh = refreshPlate->addButton("refresh");
        refresh->setName("scan-button");
        refresh->setToolTip("Scan again (Ctrl+R)");
        refresh->onClicked = [this] { m_owner->startScan(); };

        navigation->setName("navigation");
        navigation->forward()->setVisible(false);
        navigation->back()->setName("back-button");
        navigation->back()->setToolTip("Back to Overview (Alt+←)");
        navigation->back()->onClicked = [this] { m_owner->goBack(); };

        title->setName("page-title");
        title->setElide(Label::Elide::Right);
        title->setColor(textAlpha(0.85));
        refreshChrome();
    }

    void refreshChrome()
    {
        refresh->setEnabled(!m_owner->isBusy());
        const bool onOverview = m_owner->currentPage() == "overview";
        navigation->setVisible(!onOverview);
        title->setText(pageTitle());
        requestLayout();
        requestPaint();
    }

protected:
    void layout() override
    {
        const Theme& theme = Theme::current();
        const double h = geometry().height;
        const double sidebar = m_owner->sidebarWidth();

        // Refresh sits in the sidebar's top-right corner, on the controls' line.
        const SizeF plate = refreshPlate->sizeHint();
        refreshPlate->setGeometry({sidebar - 12 - plate.width, centeredStart(h, plate.height), plate.width,
                                   plate.height});

        // Back and the page title line up from the sidebar's edge, as Settings.
        double titleX = sidebar + 14;
        if (navigation->isVisible()) {
            const SizeF nav = navigation->sizeHint();
            const double navX = sidebar + 10;
            navigation->setGeometry({navX, centeredStart(h, nav.height), nav.width, nav.height});
            titleX = navX + nav.width + 10;
        }
        const double titleSize = std::max(theme.fontPointSize, 1.0) * 4.0 / 3.0 + 1.0;
        if (titleSize != m_titleSize) {
            m_titleSize = titleSize;
            title->setFontSize(titleSize);
        }
        const Window* window = this->window();
        const bool active = !window || window->isActive();
        title->setColor(active ? textAlpha(0.85) : ColorRecipe(theme.disabledText));
        placeLabel(title, titleX, 0, std::max(0.0, geometry().width - titleX - 16), h);
    }

private:
    std::string pageTitle() const
    {
        if (m_owner->currentPage() == "overview")
            return "Overview";
        if (const core::Category* cat = m_owner->category(m_owner->currentPage()))
            return cat->title;
        for (const core::ScannerInfo& scanner : core::scanners()) {
            if (scanner.id == m_owner->currentPage())
                return scanner.title;
        }
        return "";
    }

    MainWindow* m_owner;
    HeaderButtonGroup* refreshPlate;
    HeaderButton* refresh = nullptr;
    NavigationButtons* navigation;
    Label* title;
    double m_titleSize = 0;
};

// ===========================================================================
// Sidebar: full height, icon tiles and group captions like Cutefish Settings.
// ===========================================================================

class MainWindow::SidebarRow : public View
{
public:
    SidebarRow(MainWindow* owner, std::string rowKey, std::string rowTitle, std::string glyph)
        : m_owner(owner)
        , m_key(std::move(rowKey))
        , m_color(sidebarColorFor(m_key))
        , icon(addChild<Icon>("sdc-" + (glyph.empty() ? m_key : glyph), 16))
        , title(addLabel(this, sidebarFontSize(), 400))
    {
        setName("sidebar-" + m_key);
        setCursorShape(CursorShape::Pointer);
        icon->setColor(ColorRecipe(Color::rgb(0xFFFFFF)));
        title->setText(std::move(rowTitle));
        title->setElide(Label::Elide::Right);
        title->setColor(ColorRecipe(ColorId::Text));
    }

    SizeF sizeHint() const override { return {0, kSidebarRowHeight}; }

    void setSelected(bool selected)
    {
        if (m_selected != selected) {
            m_selected = selected;
            requestPaint();
        }
    }
    void setRowOpacity(double opacity) { setOpacity(opacity); }

    std::function<void()> onClicked;

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double h = geometry().height;
        const double tileX = (kSidebarIconTile - 16) / 2;
        icon->setGeometry({tileX, centeredStart(h, 16), 16, 16});
        const double textX = 5 + kSidebarIconTile + 8;
        placeLabel(title, textX, 0, std::max(0.0, w - textX - 10), h);
    }

    void paint(Painter& painter) override
    {
        const RectF rect = localRect();
        const Theme& theme = Theme::current();
        if (m_selected)
            painter.fillRoundedRect(rect, theme.mediumRadius, theme.text.withAlpha(theme.darkMode ? 0.10 : 0.06));
        else if (m_hovered || m_pressed)
            painter.fillRoundedRect(rect, theme.mediumRadius, theme.text.withAlpha(m_pressed ? 0.10 : 0.045));
        if (hasVisibleFocus())
            painter.strokeRoundedRect(rect, theme.mediumRadius, theme.highlight, 2);
        const RectF tile {5, centeredStart(rect.height, kSidebarIconTile), kSidebarIconTile, kSidebarIconTile};
        painter.fillRoundedRect(tile, 6, LinearGradient::vertical(tile, m_color.lighter(1.15), m_color), themeCorners());
    }

    bool acceptsPointer() const override { return true; }
    bool acceptsFocus() const override { return true; }

    void pointerEnter() override
    {
        m_hovered = true;
        requestPaint();
    }

    void pointerLeave() override
    {
        m_hovered = false;
        m_pressed = false;
        requestPaint();
    }

    void pointerPress(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left)
            return;
        m_pressed = true;
        requestPaint();
    }

    void pointerRelease(const PointerEvent& event) override
    {
        if (event.button != MouseButton::Left || !m_pressed)
            return;
        m_pressed = false;
        requestPaint();
        if (localRect().contains(event.position) && onClicked)
            onClicked();
    }

    bool keyPress(const KeyEvent& event) override
    {
        if ((event.key == key::Return || event.key == key::Space) && onClicked) {
            onClicked();
            return true;
        }
        return false;
    }

private:
    MainWindow* m_owner;
    std::string m_key;
    Color m_color;
    Icon* icon;
    Label* title;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

class MainWindow::Sidebar : public View
{
public:
    explicit Sidebar(MainWindow* owner)
        : m_owner(owner)
    {
        setName("sidebar");
        m_overview = addRow(owner, "overview", "Overview");
        m_systemCaption = addCaption("System");
        static const std::set<std::string> systemIds = {"kernels", "package-cache", "unused-packages", "snaps",
                                                        "flatpak", "journal", "crashes", "rotated-logs"};
        for (const core::ScannerInfo& scanner : core::scanners()) {
            if (systemIds.count(scanner.id))
                m_systemRows.push_back(addRow(owner, scanner.id, scanner.title));
        }
        m_personalCaption = addCaption("Personal");
        for (const core::ScannerInfo& scanner : core::scanners()) {
            if (!systemIds.count(scanner.id))
                m_personalRows.push_back(addRow(owner, scanner.id, scanner.title));
        }
    }

    void refresh()
    {
        for (auto& [key, row] : m_rows) {
            row->setSelected(m_owner->currentPage() == key);
            if (key == "overview") {
                row->setRowOpacity(1.0);
                continue;
            }
            const core::Category* cat = m_owner->category(key);
            row->setRowOpacity(cat && !cat->available ? 0.55 : 1.0);
        }
    }

    SizeF sizeHint() const override { return {0, place(false, 0)}; }

protected:
    void layout() override { place(true, geometry().width); }

private:
    Label* addCaption(const std::string& text)
    {
        Label* caption = addLabel(this, sidebarFontSize(), 600);
        caption->setText(text);
        caption->setColor(textAlpha(0.5));
        caption->setVerticallyCentered(true);
        return caption;
    }

    SidebarRow* addRow(MainWindow* owner, const std::string& key, const std::string& title)
    {
        auto* row = addChild<SidebarRow>(owner, key, title, key);
        row->onClicked = [owner, key] { owner->showPage(key); };
        m_rows[key] = row;
        return row;
    }

    double place(bool apply, double width) const
    {
        const double x = kSidebarMargin;
        const double w = std::max(0.0, width - 2 * kSidebarMargin);
        double y = 8;
        const auto row = [&](SidebarRow* view) {
            if (apply)
                view->setGeometry({x, y, w, kSidebarRowHeight});
            y += kSidebarRowHeight;
        };
        const auto caption = [&](Label* label) {
            if (apply)
                label->setGeometry({x + 2, y, std::max(0.0, w - 4), kSidebarCaptionHeight});
            y += kSidebarCaptionHeight;
        };
        row(m_overview);
        y += 16;
        caption(m_systemCaption);
        y += 6;
        for (size_t i = 0; i < m_systemRows.size(); ++i) {
            if (i > 0)
                y += kSidebarRowSpacing;
            row(m_systemRows[i]);
        }
        y += 14;
        caption(m_personalCaption);
        y += 6;
        for (size_t i = 0; i < m_personalRows.size(); ++i) {
            if (i > 0)
                y += kSidebarRowSpacing;
            row(m_personalRows[i]);
        }
        return y + 8;
    }

    MainWindow* m_owner;
    SidebarRow* m_overview = nullptr;
    Label* m_systemCaption = nullptr;
    Label* m_personalCaption = nullptr;
    std::vector<SidebarRow*> m_systemRows;
    std::vector<SidebarRow*> m_personalRows;
    std::map<std::string, SidebarRow*> m_rows;
};

// ===========================================================================
// Overview page
// ===========================================================================

class MainWindow::OverviewPage : public View
{
public:
    explicit OverviewPage(MainWindow& owner)
        : m_owner(owner)
        , m_busy(addChild<BusyIndicator>())
        , m_scanTitle(addLabel(this, 18, 600))
        , m_scanText(addLabel(this, 13))
        , m_selectedPre(addLabel(this, 13, 500))
        , m_selectedBig(addLabel(this, 38, 800))
        , m_selectedCaption(addLabel(this, 14))
        , m_safeButton(addChild<Button>("Select all Safe items"))
        , m_clearButton(addChild<Button>("Unselect everything"))
        , m_stepsPanel(addChild<Panel>())
        , m_groupTitle(addLabel(this, 14, 700))
        , m_groupDesc(wrappedLabel(this, "Tick a box to clean that whole category. Click the row itself to open "
                                         "it, read what it is, and choose single items.", 12, 400, 0.55))
        , m_rowsPanel(addChild<Panel>())
        , m_disksTitle(addLabel(this, 14, 700))
        , m_disksDesc(addLabel(this, 12))
        , m_disksPanel(addChild<Panel>())
        , m_unavailable(wrappedLabel(this, "", 11.5, 400, 0.5))
        , m_promisesPanel(addChild<Panel>())
        , m_promisesHeading(addLabel(m_promisesPanel, 13, 700))
        , m_promisesBody(wrappedLabel(m_promisesPanel, "", 12.5, 400, 0.75))
        , m_legendTitle(addLabel(this, 14, 700))
        , m_legendPanel(addChild<Panel>())
    {
        setName("overview-page");
        m_scanTitle->setText("Looking for wasted space…");
        m_scanTitle->setTextAlignment(Label::TextAlignment::Center);
        m_scanText->setText("Nothing is changed while scanning.");
        m_scanText->setTextAlignment(Label::TextAlignment::Center);
        m_scanText->setColor(textAlpha(0.55));
        m_selectedPre->setText("Selected to clean");
        m_selectedPre->setColor(textAlpha(0.6));
        m_selectedPre->setTextAlignment(Label::TextAlignment::Center);
        m_selectedBig->setTextAlignment(Label::TextAlignment::Center);
        m_selectedBig->setFontFeatures({{"tnum", 1}});
        m_selectedCaption->setTextAlignment(Label::TextAlignment::Center);
        m_selectedCaption->setColor(textAlpha(0.55));
        m_safeButton->setName("select-safe");
        m_clearButton->setName("select-none");
        m_safeButton->onClicked = [this] {
            m_owner.selectWhere([](const core::Category&, const core::Item& item) { return item.risk == core::Risk::Safe; });
        };
        m_clearButton->onClicked = [this] {
            m_owner.selectWhere([](const core::Category&, const core::Item&) { return false; });
        };

        m_scanningEmpty = m_owner.isScanning() && m_owner.categories().empty();
        m_busy->setVisible(m_scanningEmpty);
        m_scanTitle->setVisible(m_scanningEmpty);
        m_scanText->setVisible(m_scanningEmpty);
        const bool showHero = !m_scanningEmpty;
        for (View* view : {static_cast<View*>(m_selectedPre), static_cast<View*>(m_selectedBig),
                           static_cast<View*>(m_selectedCaption), static_cast<View*>(m_safeButton),
                           static_cast<View*>(m_clearButton), static_cast<View*>(m_stepsPanel)})
            view->setVisible(showHero);
        if (showHero)
            buildSteps();

        // What can be cleaned, biggest first.
        std::vector<const core::Category*> ranked;
        for (const auto& [id, cat] : m_owner.categories()) {
            if (cat.available && cat.error.empty() && cat.total() > 0)
                ranked.push_back(&cat);
        }
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const core::Category* a, const core::Category* b) { return a->total() > b->total(); });
        m_rowsPanel->setVisible(!ranked.empty());
        m_groupTitle->setVisible(!ranked.empty());
        m_groupDesc->setVisible(!ranked.empty());
        if (!ranked.empty()) {
            m_groupTitle->setText("What can be cleaned");
            const double biggest = double(ranked.front()->total() || 1);
            const size_t count = ranked.size();
            double safeTotal = 0;
            for (const core::Category* cat : ranked) {
                for (const core::Item& item : cat->items) {
                    if (item.risk == core::Risk::Safe && !item.blocked)
                        safeTotal += item.chosenSize(item.defaultChoice);
                }
                auto* row = m_rowsPanel->addChild<OvCategoryRow>(m_owner, cat->id, m_rows.size() + 1 < count, biggest);
                m_rows.push_back(row);
            }
            m_safeButton->setToolTip("Ticks everything marked Safe (" + core::humanSize(safeTotal) + ")");
        }

        // Disks.
        const auto disks = m_owner.disks();
        m_disksPanel->setVisible(!disks.empty());
        m_disksTitle->setVisible(!disks.empty());
        m_disksDesc->setVisible(!disks.empty());
        if (!disks.empty()) {
            m_disksTitle->setText("Your disks");
            m_disksDesc->setText(core::osPrettyName());
            m_disksDesc->setColor(textAlpha(0.55));
            for (size_t i = 0; i < disks.size(); ++i)
                m_diskRows.push_back(m_disksPanel->addChild<DiskRow>(disks[i], i + 1 < disks.size()));
        }

        // Unavailable categories note.
        std::vector<std::string> unavailable;
        for (const auto& [id, cat] : m_owner.categories()) {
            if (!cat.available)
                unavailable.push_back(cat.title);
        }
        if (!unavailable.empty()) {
            std::string text = "Not needed on this system: ";
            for (size_t i = 0; i < unavailable.size(); ++i) {
                if (i)
                    text += ", ";
                text += unavailable[i];
            }
            text += ".";
            m_unavailable->setText(text);
        } else {
            m_unavailable->setVisible(false);
        }

        // Promises.
        m_promisesHeading->setText("What this app never touches");
        m_promisesBody->setText(
                "• Your personal files — documents, photos, music, downloads, projects.\n"
                "• App settings, passwords, browser history and bookmarks.\n"
                "• The kernel you are running, and always one fallback kernel.\n"
                "• Anything you don't see listed here.\n\n"
                "Nothing is deleted until you press “Clean Selected…” and confirm. You can see the exact "
                "commands before they run. Only items marked Safe are selected for you; everything else "
                "you choose yourself.");
        m_promisesBody->setWrapAnywhere(false);

        // Legend.
        m_legendTitle->setText("What the labels mean");
        for (const LegendItem& item : kLegend) {
            LegendRow row;
            row.dot = m_legendPanel->addChild<RiskDot>(item.risk);
            row.label = m_legendPanel->addChild<Label>();
            row.label->setFontSize(13);
            row.label->setWeight(600);
            row.label->setText(item.label);
            row.text = wrappedLabel(m_legendPanel, item.meaning, 12, 400, 0.6);
            row.text->setWrapAnywhere(false);
            m_legendRows.push_back(row);
        }

        m_stepsPanel->setClipsChildren(true);
        m_rowsPanel->setClipsChildren(true);
        m_disksPanel->setClipsChildren(true);
        m_legendPanel->setClipsChildren(true);
        sync();
    }

    void sync()
    {
        const core::Category* dummy = nullptr;
        (void)dummy;
        m_selectedBig->setText(core::humanSize(m_owner.totalSelectedSize()));
        uint64_t total = 0;
        for (const auto& [id, cat] : m_owner.categories()) {
            if (cat.available && cat.error.empty())
                total += cat.total();
        }
        m_selectedCaption->setText("out of " + core::humanSize(total) + " that could be freed"
                                   + (m_owner.isScanning() ? " (still scanning…)" : ""));
        for (OvCategoryRow* row : m_rows)
            row->sync();
        requestPaint();
    }

    SizeF sizeHint() const override { return {0, place(false, 0)}; }
    double heightForWidth(double width) const override { return place(false, width); }

protected:
    void layout() override { place(true, geometry().width); }

private:
    struct LegendRow
    {
        RiskDot* dot = nullptr;
        Label* label = nullptr;
        Label* text = nullptr;
    };

    void buildSteps()
    {
        static const char* numbers[] = {"1", "2", "3"};
        static const char* texts[] = {"Tick the boxes of what you want to remove",
                                      "Click a row to see what it is and pick single items",
                                      "Press “Clean Selected…” and confirm"};
        for (int i = 0; i < 3; ++i) {
            Label* number = addLabel(m_stepsPanel, 18, 800);
            number->setText(numbers[i]);
            number->setColor(ColorRecipe(ColorId::Highlight));
            number->setTextAlignment(Label::TextAlignment::Center);
            m_stepNumbers[i] = number;
            Label* text = wrappedLabel(m_stepsPanel, texts[i], 11.5, 400, 0.62, Label::TextAlignment::Center);
            text->setWrapAnywhere(false);
            m_stepTexts[i] = text;
        }
    }

    double place(bool apply, double width) const
    {
        const double innerW = std::min(std::max(0.0, width - 32), kContentMax);
        const double x = std::round((width - innerW) / 2);
        double y = kHeaderHeight + kPageTopMargin;
        if (m_scanningEmpty) {
            if (apply) {
                m_busy->setGeometry({x + centeredStart(innerW, 22), y, 22, 22});
                placeLabel(m_scanTitle, x, y + 34, innerW, 28);
                placeLabel(m_scanText, x, y + 64, innerW, 20);
            }
            return y + 110 + pageBottomInset();
        }

        placeLabel(m_selectedPre, x, y, innerW, 20);
        y += 22;
        placeLabel(m_selectedBig, x, y, innerW, 46);
        y += 48;
        placeLabel(m_selectedCaption, x, y, innerW, 20);
        y += 28;
        const SizeF safeHint = m_safeButton->sizeHint();
        const SizeF clearHint = m_clearButton->sizeHint();
        const double buttonsW = std::ceil(safeHint.width) + 8 + std::ceil(clearHint.width);
        const double buttonsH = std::max(std::ceil(safeHint.height), std::ceil(clearHint.height));
        const double bx = x + centeredStart(innerW, buttonsW);
        if (apply) {
            m_safeButton->setGeometry({bx, y, std::ceil(safeHint.width), buttonsH});
            m_clearButton->setGeometry({bx + std::ceil(safeHint.width) + 8, y, std::ceil(clearHint.width), buttonsH});
        }
        y += buttonsH + 18;

        // Steps card.
        const double stepsH = 86;
        if (apply)
            m_stepsPanel->setGeometry({x, y, innerW, stepsH});
        const double pad = 14;
        const double gap = 12;
        const double colW = std::max(60.0, (innerW - 2 * pad - 2 * gap) / 3);
        for (int i = 0; i < 3; ++i) {
            const double cx = pad + i * (colW + gap);
            if (apply) {
                placeLabel(m_stepNumbers[i], cx, 12, colW, 24);
                const double th = labelHeight(m_stepTexts[i], colW - 6);
                m_stepTexts[i]->setGeometry({cx + 3, 40, colW - 6, th});
            }
        }
        y += stepsH + 22;

        // Categories.
        if (!m_rows.empty()) {
            placeLabel(m_groupTitle, x, y, innerW, 22);
            y += 24;
            const double descH = labelHeight(m_groupDesc, innerW);
            if (apply)
                m_groupDesc->setGeometry({x, y, innerW, descH});
            y += descH + 10;
            const double rowsH = double(m_rows.size()) * kCategoryRowHeight;
            if (apply) {
                m_rowsPanel->setGeometry({x, y, innerW, rowsH});
                for (size_t i = 0; i < m_rows.size(); ++i)
                    m_rows[i]->setGeometry({0, double(i) * kCategoryRowHeight, innerW, kCategoryRowHeight});
            }
            y += rowsH + 22;
        }

        // Disks.
        if (!m_diskRows.empty()) {
            placeLabel(m_disksTitle, x, y, innerW, 22);
            y += 24;
            placeLabel(m_disksDesc, x, y, innerW, 18);
            y += 26;
            const double rowsH = double(m_diskRows.size()) * kDiskRowHeight;
            if (apply) {
                m_disksPanel->setGeometry({x, y, innerW, rowsH});
                for (size_t i = 0; i < m_diskRows.size(); ++i)
                    m_diskRows[i]->setGeometry({0, double(i) * kDiskRowHeight, innerW, kDiskRowHeight});
            }
            y += rowsH + 16;
        }

        if (m_unavailable->isVisible()) {
            const double h = labelHeight(m_unavailable, innerW);
            if (apply)
                m_unavailable->setGeometry({x, y, innerW, h});
            y += h + 12;
        }

        // Promises card.
        {
            const double padX = 16;
            const double padY = 14;
            const double headingH = std::ceil(m_promisesHeading->sizeHint().height);
            const double bodyW = std::max(100.0, innerW - 2 * padX);
            const double bodyH = labelHeight(m_promisesBody, bodyW);
            const double panelH = padY + headingH + 6 + bodyH + padY;
            if (apply) {
                m_promisesPanel->setGeometry({x, y, innerW, panelH});
                m_promisesHeading->setGeometry({padX, padY, bodyW, headingH});
                m_promisesBody->setGeometry({padX, padY + headingH + 6, bodyW, bodyH});
            }
            y += panelH + 22;
        }

        // Legend.
        placeLabel(m_legendTitle, x, y, innerW, 22);
        y += 26;
        {
            const double padX = 16;
            const double padY = 8;
            const double textX = padX + 10 + 12;
            const double textW = std::max(100.0, innerW - textX - padX);
            std::vector<double> heights;
            double totalH = padY;
            for (const LegendRow& row : m_legendRows) {
                const double labelH = std::ceil(row.label->sizeHint().height);
                const double textH = labelHeight(row.text, textW);
                const double rowH = std::max(18.0, labelH + 2 + textH);
                heights.push_back(rowH);
                totalH += rowH + 10;
            }
            totalH += padY - 10;
            if (apply) {
                m_legendPanel->setGeometry({x, y, innerW, totalH});
                double ry = padY;
                for (size_t i = 0; i < m_legendRows.size(); ++i) {
                    const LegendRow& row = m_legendRows[i];
                    row.dot->setGeometry({padX, ry + 5, 10, 10});
                    row.label->setGeometry({textX, ry, textW, std::ceil(row.label->sizeHint().height)});
                    const double labelH = std::ceil(row.label->sizeHint().height);
                    const double textH = labelHeight(row.text, textW);
                    row.text->setGeometry({textX, ry + labelH + 2, textW, textH});
                    ry += heights[i] + 10;
                }
            }
            y += totalH + 22;
        }
        return y + 8 + pageBottomInset();
    }

    MainWindow& m_owner;
    bool m_scanningEmpty = false;
    BusyIndicator* m_busy;
    Label* m_scanTitle;
    Label* m_scanText;
    Label* m_selectedPre;
    Label* m_selectedBig;
    Label* m_selectedCaption;
    Button* m_safeButton;
    Button* m_clearButton;
    Panel* m_stepsPanel;
    Label* m_stepNumbers[3] = {nullptr, nullptr, nullptr};
    Label* m_stepTexts[3] = {nullptr, nullptr, nullptr};
    Label* m_groupTitle;
    Label* m_groupDesc;
    Panel* m_rowsPanel;
    std::vector<OvCategoryRow*> m_rows;
    Label* m_disksTitle;
    Label* m_disksDesc;
    Panel* m_disksPanel;
    std::vector<DiskRow*> m_diskRows;
    Label* m_unavailable;
    Panel* m_promisesPanel;
    Label* m_promisesHeading;
    Label* m_promisesBody;
    Label* m_legendTitle;
    Panel* m_legendPanel;
    std::vector<LegendRow> m_legendRows;
};

// ===========================================================================
// Category page
// ===========================================================================

class MainWindow::CategoryPage : public View
{
public:
    CategoryPage(MainWindow& owner, std::string categoryId)
        : m_owner(owner)
        , m_categoryId(std::move(categoryId))
    {
        setName("category-page-" + m_categoryId);
        const core::Category* cat = m_owner.category(m_categoryId);
        if (!cat)
            return;
        m_available = cat->available;
        m_icon = addChild<Icon>("sdc-" + m_categoryId, 48);
        m_icon->setColor(textAlpha(0.55));
        m_title = addLabel(this, 24, 700);
        m_title->setText(cat->title);
        m_title->setElide(Label::Elide::Right);
        m_meta = addLabel(this, 15, 600);
        m_lock = addChild<Icon>("sdc-lock", 18);
        m_lock->setColor(textAlpha(0.55));
        m_lock->setToolTip("Needs your password, because these files belong to the system");
        if (!m_available) {
            m_icon->setVisible(false);
            m_title->setVisible(false);
            m_meta->setVisible(false);
            m_lock->setVisible(false);
            m_emptyIcon = addChild<Icon>("sdc-" + m_categoryId, 56);
            m_emptyIcon->setColor(textAlpha(0.25));
            m_emptyTitle = addLabel(this, 18, 600);
            m_emptyTitle->setText("Not needed on this system");
            m_emptyTitle->setTextAlignment(Label::TextAlignment::Center);
            m_emptyText = wrappedLabel(this, cat->unavailableReason, 13, 400, 0.6, Label::TextAlignment::Center);
            m_emptyText->setWrapAnywhere(false);
            return;
        }
        m_badge = addChild<RiskBadge>(cat->risk);

        if (!cat->error.empty())
            m_notices.push_back(addChild<NoticeCard>(cat->error, true));
        for (const std::string& warning : cat->warnings)
            m_notices.push_back(addChild<NoticeCard>(warning, true));
        if (!cat->explanation.tip.empty())
            m_tip = addChild<NoticeCard>("Tip: " + cat->explanation.tip, false);

        const core::Explanation& e = cat->explanation;
        for (const auto& [heading, body] : std::vector<std::pair<const char*, const std::string>> {
                     {"What is it?", e.what}, {"Why does it get so big?", e.why},
                     {"Is it safe to delete?", e.safe}, {"What this app will do", e.how}}) {
            if (body.empty())
                continue;
            ExplCard card;
            card.panel = addChild<Panel>();
            card.heading = addLabel(card.panel, 13, 700);
            card.heading->setText(heading);
            card.body = wrappedLabel(card.panel, body, 12.5, 400, 0.78);
            card.body->setWrapAnywhere(false);
            m_cards.push_back(card);
        }
        for (const std::string& line : cat->info) {
            Label* label = wrappedLabel(this, line, 12, 400, 0.55);
            label->setWrapAnywhere(false);
            m_info.push_back(label);
        }

        if (!cat->items.empty()) {
            m_itemsTitle = addLabel(this, 14, 700);
            m_itemsTitle->setText("Found on this computer");
            m_itemsDesc = wrappedLabel(this, "Ticked items will be removed when you press “Clean Selected…”. "
                                             "Click a row to tick or untick it.", 12, 400, 0.55);
            m_itemsDesc->setWrapAnywhere(false);
            m_selectAll = addChild<Button>("Select all");
            m_selectAll->setName("select-all-items");
            m_unselectAll = addChild<Button>("Unselect all");
            m_unselectAll->setName("unselect-all-items");
            m_selectAll->onClicked = [this] { m_owner.setCategorySelected(m_categoryId, true); };
            m_unselectAll->onClicked = [this] { m_owner.setCategorySelected(m_categoryId, false); };
            m_itemsPanel = addChild<Panel>();
            m_itemsPanel->setClipsChildren(true);
            for (size_t i = 0; i < cat->items.size(); ++i) {
                const core::Item& item = cat->items[i];
                m_itemRows.push_back(m_itemsPanel->addChild<ItemRow>(
                        m_owner, m_categoryId, item.id, item.risk != cat->risk, i + 1 < cat->items.size()));
            }
        }

        if (!cat->settings.empty()) {
            m_settingsTitle = addLabel(this, 14, 700);
            m_settingsTitle->setText("Keep it from growing again");
            m_settingsDesc = wrappedLabel(this, "These change a system setting right away when you press Apply "
                                                "(needs your password).", 12, 400, 0.55);
            m_settingsDesc->setWrapAnywhere(false);
            m_settingsPanel = addChild<Panel>();
            m_settingsPanel->setClipsChildren(true);
            for (size_t i = 0; i < cat->settings.size(); ++i)
                m_settingRows.push_back(m_settingsPanel->addChild<SettingRow>(
                        m_owner, m_categoryId, cat->settings[i], i + 1 < cat->settings.size()));
        }
        updateMeta(*cat);
    }

    void sync()
    {
        const core::Category* cat = m_owner.category(m_categoryId);
        if (!cat || !m_available)
            return;
        updateMeta(*cat);
        for (ItemRow* row : m_itemRows)
            row->sync();
        for (SettingRow* row : m_settingRows)
            row->setControlsEnabled(!m_owner.isBusy());
        requestPaint();
    }

    SizeF sizeHint() const override { return {0, place(false, 0)}; }
    double heightForWidth(double width) const override { return place(false, width); }

protected:
    void layout() override { place(true, geometry().width); }

private:
    struct ExplCard
    {
        Panel* panel = nullptr;
        Label* heading = nullptr;
        Label* body = nullptr;
    };

    void updateMeta(const core::Category& cat) const
    {
        const uint64_t total = cat.total();
        const std::string size = total ? (cat.sizeIsEstimate ? "About " : "") + core::humanSize(total) + " can be freed"
                                       : "Nothing to clean right now";
        m_meta->setText(size);
        m_badge->setVisible(total > 0);
        m_lock->setVisible(cat.needsAdmin && total > 0);
    }

    double place(bool apply, double width) const
    {
        const double innerW = std::min(std::max(0.0, width - 32), kContentMax);
        const double x = std::round((width - innerW) / 2);
        double y = kHeaderHeight + kPageTopMargin;
        if (!m_available) {
            if (apply) {
                m_emptyIcon->setGeometry({x + centeredStart(innerW, 56), y + 24, 56, 56});
                placeLabel(m_emptyTitle, x, y + 96, innerW, 28);
                const double h = labelHeight(m_emptyText, std::min(innerW, 480.0));
                const double tx = x + centeredStart(innerW, std::min(innerW, 480.0));
                m_emptyText->setGeometry({tx, y + 132, std::min(innerW, 480.0), h});
            }
            return y + 190 + pageBottomInset();
        }

        // Head: icon, title, meta row.
        if (apply)
            m_icon->setGeometry({x, y + 2, 48, 48});
        const double tx = x + 64;
        const double tw = std::max(100.0, innerW - 64);
        if (apply)
            m_title->setGeometry({tx, y - 2, tw, std::ceil(m_title->sizeHint().height)});
        const double metaY = y + 34;
        const std::string metaText = m_meta->text();
        const double metaW = std::ceil(m_meta->sizeHint().width);
        if (apply)
            placeLabel(m_meta, tx, metaY, metaW + 2, 24);
        double mx = tx + metaW + 12;
        if (m_badge->isVisible()) {
            const SizeF badge = m_badge->sizeHint();
            if (apply)
                m_badge->setGeometry({mx, metaY + centeredStart(24, badge.height), badge.width, badge.height});
            mx += badge.width + 10;
        }
        if (m_lock->isVisible() && apply)
            m_lock->setGeometry({mx, metaY + centeredStart(24, 18), 18, 18});
        y += std::max(48.0, 34.0 + 24.0) + 18;

        // Notices and warnings.
        for (NoticeCard* notice : m_notices) {
            const double h = notice->heightForWidth(innerW);
            if (apply)
                notice->setGeometry({x, y, innerW, h});
            y += h + 10;
        }

        // Explanation cards in a responsive two-column grid.
        if (!m_cards.empty()) {
            const int cols = innerW >= 620 ? 2 : 1;
            const double gap = 12;
            const double cardW = cols == 2 ? (innerW - gap) / 2 : innerW;
            const double padX = 16;
            const double padY = 14;
            const double headH = std::ceil(m_cards[0].heading->sizeHint().height);
            const double bodyW = std::max(80.0, cardW - 2 * padX);
            std::vector<double> heights(m_cards.size());
            for (size_t i = 0; i < m_cards.size(); ++i)
                heights[i] = padY + headH + 4 + labelHeight(m_cards[i].body, bodyW) + padY;
            for (size_t i = 0; i < m_cards.size();) {
                if (cols == 2) {
                    const size_t j = i + 1 < m_cards.size() ? i + 1 : i;
                    const double rowH = std::max(heights[i], heights[j]);
                    if (apply) {
                        m_cards[i].panel->setGeometry({x, y, cardW, rowH});
                        m_cards[i].heading->setGeometry({padX, padY, bodyW, headH});
                        m_cards[i].body->setGeometry({padX, padY + headH + 4, bodyW,
                                                      labelHeight(m_cards[i].body, bodyW)});
                    }
                    if (j != i) {
                        if (apply) {
                            m_cards[j].panel->setGeometry({x + cardW + gap, y, cardW, rowH});
                            m_cards[j].heading->setGeometry({padX, padY, bodyW, headH});
                            m_cards[j].body->setGeometry({padX, padY + headH + 4, bodyW,
                                                          labelHeight(m_cards[j].body, bodyW)});
                        }
                        i += 2;
                    } else {
                        i += 1;
                    }
                    y += rowH + gap;
                } else {
                    if (apply) {
                        m_cards[i].panel->setGeometry({x, y, cardW, heights[i]});
                        m_cards[i].heading->setGeometry({padX, padY, bodyW, headH});
                        m_cards[i].body->setGeometry({padX, padY + headH + 4, bodyW,
                                                      labelHeight(m_cards[i].body, bodyW)});
                    }
                    y += heights[i] + gap;
                    i += 1;
                }
            }
            y += 4;
        }

        if (m_tip) {
            const double h = m_tip->heightForWidth(innerW);
            if (apply)
                m_tip->setGeometry({x, y, innerW, h});
            y += h + 12;
        }
        for (Label* label : m_info) {
            const double h = labelHeight(label, innerW);
            if (apply)
                label->setGeometry({x, y, innerW, h});
            y += h + 5;
        }
        if (!m_info.empty())
            y += 8;

        // Items.
        if (!m_itemRows.empty()) {
            const SizeF a = m_selectAll->sizeHint();
            const SizeF b = m_unselectAll->sizeHint();
            const double btnH = std::max(std::ceil(a.height), std::ceil(b.height));
            const double bwA = std::ceil(a.width);
            const double bwB = std::ceil(b.width);
            if (apply) {
                m_unselectAll->setGeometry({x + innerW - bwB, y - 5, bwB, btnH});
                m_selectAll->setGeometry({x + innerW - bwB - 8 - bwA, y - 5, bwA, btnH});
                placeLabel(m_itemsTitle, x, y, std::max(100.0, innerW - bwA - bwB - 24), 22);
            }
            y += 26;
            const double descH = labelHeight(m_itemsDesc, innerW);
            if (apply)
                m_itemsDesc->setGeometry({x, y, innerW, descH});
            y += descH + 10;
            double totalH = 0;
            std::vector<double> rowHeights;
            for (ItemRow* row : m_itemRows) {
                const double h = row->rowHeight(innerW);
                rowHeights.push_back(h);
                totalH += h;
            }
            if (apply) {
                m_itemsPanel->setGeometry({x, y, innerW, totalH});
                double ry = 0;
                for (size_t i = 0; i < m_itemRows.size(); ++i) {
                    m_itemRows[i]->setGeometry({0, ry, innerW, rowHeights[i]});
                    ry += rowHeights[i];
                }
            }
            y += totalH + 22;
        }

        // Settings.
        if (!m_settingRows.empty()) {
            placeLabel(m_settingsTitle, x, y, innerW, 22);
            y += 26;
            const double descH = labelHeight(m_settingsDesc, innerW);
            if (apply)
                m_settingsDesc->setGeometry({x, y, innerW, descH});
            y += descH + 10;
            const double rowH = 78;
            const double totalH = double(m_settingRows.size()) * rowH;
            if (apply) {
                m_settingsPanel->setGeometry({x, y, innerW, totalH});
                for (size_t i = 0; i < m_settingRows.size(); ++i)
                    m_settingRows[i]->setGeometry({0, double(i) * rowH, innerW, rowH});
            }
            y += totalH + 22;
        }
        return y + 8 + pageBottomInset();
    }

    MainWindow& m_owner;
    std::string m_categoryId;
    bool m_available = true;
    Icon* m_icon = nullptr;
    Label* m_title = nullptr;
    Label* m_meta = nullptr;
    RiskBadge* m_badge = nullptr;
    Icon* m_lock = nullptr;
    Icon* m_emptyIcon = nullptr;
    Label* m_emptyTitle = nullptr;
    Label* m_emptyText = nullptr;
    std::vector<NoticeCard*> m_notices;
    NoticeCard* m_tip = nullptr;
    std::vector<ExplCard> m_cards;
    std::vector<Label*> m_info;
    Label* m_itemsTitle = nullptr;
    Label* m_itemsDesc = nullptr;
    Button* m_selectAll = nullptr;
    Button* m_unselectAll = nullptr;
    Panel* m_itemsPanel = nullptr;
    std::vector<ItemRow*> m_itemRows;
    Label* m_settingsTitle = nullptr;
    Label* m_settingsDesc = nullptr;
    Panel* m_settingsPanel = nullptr;
    std::vector<SettingRow*> m_settingRows;
};

// ===========================================================================
// Root: header, sidebar, page area, bottom bar
// ===========================================================================

class MainWindow::Root : public View
{
public:
    explicit Root(MainWindow* owner)
        : m_owner(owner)
        , sidebarBackdrop(addChild<SidebarBackdrop>())
        , pageScroll(addChild<PageScrollView>())
        , sidebarScroll(addChild<ScrollView>())
        , sidebar(sidebarScroll->setContent<Sidebar>(owner))
        , headerBackdrop(addChild<HeaderBackdrop>(pageScroll))
        , floatingBar(addChild<FloatingBar>())
        , divider(addChild<SidebarDivider>(kSidebarMin, kSidebarMax, kSidebarDefault))
        , header(addChild<WindowHeader>(kHeaderHeight))
        , headerContent(header->setContent<HeaderContent>(owner))
    {
        setName("root");
        header->setName("window-header");
        header->setContentUnderButtons(true);
        pageScroll->setName("page-scroll");
        sidebarScroll->setName("sidebar-scroll");
        sidebarScroll->setVerticalBarPolicy(ScrollView::BarPolicy::AsNeeded);
        headerBackdrop->setName("header-backdrop");
        floatingBar->cleanButton->onClicked = [this] { m_owner->confirmClean(); };
        divider->setName("sidebar-divider");
        divider->onResized = [this](double width) { m_owner->setSidebarWidth(width); };
        divider->onFinished = [this](double width) { m_owner->setSidebarWidth(width); };
    }

    void showPage(const std::string& key, const std::string& title)
    {
        (void)title;
        overview = nullptr;
        categoryPage = nullptr;
        if (key == "overview") {
            auto page = std::make_unique<OverviewPage>(*m_owner);
            overview = page.get();
            pageScroll->setContentView(std::move(page));
        } else {
            auto page = std::make_unique<CategoryPage>(*m_owner, key);
            categoryPage = page.get();
            pageScroll->setContentView(std::move(page));
        }
        headerContent->refreshChrome();
        sidebar->refresh();
        sidebarScroll->setScrollPosition({0, 0});
        pageScroll->setScrollPosition({0, 0});
    }

    void refreshChrome()
    {
        headerContent->refreshChrome();
        const bool scanning = m_owner->isScanning();
        int count = 0;
        for (const auto& [key, value] : m_owner->selected()) {
            if (value)
                ++count;
        }
        if (count > 0) {
            floatingBar->selectionLabel->setText("Selected: " + plural(size_t(count), "item", "items")
                                                 + " · frees about " + core::humanSize(m_owner->totalSelectedSize()));
        } else {
            floatingBar->selectionLabel->setText(scanning ? "Scanning…"
                                                          : "Nothing selected — tick what you want to clean");
        }
        floatingBar->cleanButton->setEnabled(count > 0 && !m_owner->isBusy());
    }

    void syncVisiblePage()
    {
        if (overview)
            overview->sync();
        if (categoryPage)
            categoryPage->sync();
    }

    void syncSidebar() { sidebar->refresh(); }

    void setSidebarWidth(double width)
    {
        (void)width;
        requestLayout();
        headerContent->requestLayout();
        sidebar->requestLayout();
    }

    SizeF sizeHint() const override { return {0, 0}; }

protected:
    void layout() override
    {
        const double w = geometry().width;
        const double h = geometry().height;
        const double sw = m_owner->sidebarWidth();
        header->setGeometry({0, 0, w, kHeaderHeight});
        sidebarBackdrop->setGeometry({0, 0, sw, h});
        pageScroll->setGeometry({sw, 0, std::max(0.0, w - sw), h});
        sidebarScroll->setGeometry({0, kHeaderHeight, sw, std::max(0.0, h - kHeaderHeight)});
        headerBackdrop->setGeometry({sw, 0, std::max(0.0, w - sw), kHeaderHeight});
        const double paneW = std::max(0.0, w - sw);
        const double barW = std::max(0.0, paneW - 2 * kFloatingBarMargin);
        floatingBar->setGeometry(
                {sw + kFloatingBarMargin, h - kFloatingBarMargin - kFloatingBarHeight, barW, kFloatingBarHeight});
        divider->setSidebarWidth(sw);
        divider->setGeometry({sw - SidebarDivider::kWidth / 2, 0, SidebarDivider::kWidth, h});

        // Only the sidebar shows the window's frosted backdrop; the content
        // pane is opaque, so the blur extends just past the sidebar edge.
        if (Window* win = window()) {
            const double radius = Theme::current().windowRadius;
            win->setBackgroundBlur({0, 0, std::min(w, sw + radius), h}, radius);
        }
        headerContent->requestLayout();
        if (m_lastSidebarWidth != sw) {
            sidebar->requestLayout();
            m_lastSidebarWidth = sw;
        }
    }

public:
    MainWindow* m_owner;
    SidebarBackdrop* sidebarBackdrop;
    PageScrollView* pageScroll;
    ScrollView* sidebarScroll;
    Sidebar* sidebar;
    HeaderBackdrop* headerBackdrop;
    FloatingBar* floatingBar;
    SidebarDivider* divider;
    WindowHeader* header;
    HeaderContent* headerContent;
    OverviewPage* overview = nullptr;
    CategoryPage* categoryPage = nullptr;
    double m_lastSidebarWidth = -1;
};

// ===========================================================================
// Dialogs
// ===========================================================================

struct MainWindow::ConfirmDialog::Impl
{
    MainWindow* owner = nullptr;
    core::Plan plan;
    std::unique_ptr<DialogWindow> dialog;
    ConfirmContent* content = nullptr;
};

MainWindow::ConfirmDialog::ConfirmDialog(MainWindow* owner, const core::Plan& plan)
    : m_impl(std::make_unique<Impl>())
{
    m_impl->owner = owner;
    m_impl->plan = plan;
    m_impl->dialog = std::make_unique<DialogWindow>(&owner->m_window, "Confirm cleaning", 560);
    m_impl->content = m_impl->dialog->setContent<ConfirmContent>(
            *owner, plan,
            [this] {
                m_impl->dialog->close();
                if (m_impl->owner)
                    m_impl->owner->runClean(m_impl->plan);
            },
            [this] { m_impl->dialog->close(); });
    m_impl->dialog->window()->addShortcut(NoModifier, key::Escape, [this] { m_impl->dialog->close(); });
}

MainWindow::ConfirmDialog::~ConfirmDialog() = default;

void MainWindow::ConfirmDialog::show()
{
    m_impl->dialog->show();
}

void MainWindow::ConfirmDialog::close()
{
    m_impl->dialog->close();
}

struct MainWindow::ProgressDialog::Impl
{
    MainWindow* owner = nullptr;
    std::unique_ptr<DialogWindow> dialog;
    ProgressContent* content = nullptr;
};

MainWindow::ProgressDialog::ProgressDialog(MainWindow* owner, const core::Plan& plan)
    : m_impl(std::make_unique<Impl>())
{
    (void)plan;
    m_impl->owner = owner;
    m_impl->dialog = std::make_unique<DialogWindow>(&owner->m_window, "Cleaning", 620);
    m_impl->content = m_impl->dialog->setContent<ProgressContent>([this] {
        m_impl->dialog->close();
        if (m_impl->owner)
            m_impl->owner->progressDialogClosed();
    });
    m_impl->dialog->window()->addShortcut(NoModifier, key::Escape, [this] {
        if (m_impl->content && m_impl->dialog->window() && m_impl->owner && !m_impl->owner->isCleaning())
            m_impl->dialog->close();
    });
    m_impl->dialog->onClosed = [this] {
        if (m_impl->owner)
            m_impl->owner->progressDialogClosed();
    };
}

MainWindow::ProgressDialog::~ProgressDialog() = default;

void MainWindow::ProgressDialog::show()
{
    m_impl->dialog->show();
}

void MainWindow::ProgressDialog::append(const std::string& line)
{
    if (m_impl->content)
        m_impl->content->append(line);
}

void MainWindow::ProgressDialog::finish(uint64_t freed, const std::vector<std::string>& errors)
{
    if (m_impl->content)
        m_impl->content->finish(freed, errors);
}

bool MainWindow::ProgressDialog::isShown() const
{
    return m_impl->dialog && m_impl->dialog->window() && !m_impl->dialog->window()->isHidden();
}

void MainWindow::ProgressDialog::close()
{
    if (m_impl->dialog)
        m_impl->dialog->close();
}

// ===========================================================================
// MainWindow
// ===========================================================================

MainWindow::MainWindow(std::optional<core::ScanContext> context)
    : m_fixedContext(std::move(context))
    , m_alive(std::make_shared<std::atomic_bool>(true))
{
    registerGlyphs();
    m_window.setTitle(version::kName);
    m_window.setMinimumSize({760, 520});
    m_window.resize({1120, 760});
    m_window.setRestoresSize("safe-disk-cleaner");
    m_window.setBackgroundColor(ColorId::TranslucentWindowBackground);

#ifdef SDC_ICON_INSTALLED
    {
        std::error_code error;
        if (std::filesystem::exists(SDC_ICON_INSTALLED, error))
            m_iconPath = SDC_ICON_INSTALLED;
        else
            m_iconPath = SDC_ICON_SOURCE;
    }
#endif

    auto root = std::make_unique<Root>(this);
    m_root = root.get();
    m_window.setContentView(std::move(root));
    m_toast = std::make_unique<Toast>(&m_window);
    m_window.onActiveChanged = [this] {
        m_window.setBackgroundColor(m_window.isActive() ? ColorId::TranslucentWindowBackground
                                                        : ColorId::TranslucentWindowBackgroundInactive);
        if (m_root) {
            m_root->requestPaint();
            if (m_root->headerContent)
                m_root->headerContent->requestLayout();
        }
    };

    // The application menu: About lives next to the system's Hide/Quit entries,
    // as in Cutefish Files and Settings.
    m_menu = std::make_unique<Menu>();
    Menu* application = m_menu->addSubmenu(version::kName);
    application->setRole(MenuRole::Application);
    application->addItem(std::string("About ") + version::kName, [this] { showAbout(); });
    application->addSeparator();
    application->addItem(std::string("Hide ") + version::kName, [this] { m_window.hideApplication(); });
    m_window.setMainMenu(m_menu.get());

    m_window.addShortcut(ControlModifier, key::letter('r'), [this] { startScan(); });
    m_window.addShortcut(ControlModifier, key::letter('q'), [] { Application::instance()->quit(); });
    m_window.addShortcut(AltModifier, key::Left, [this] { goBack(); });

    m_root->refreshChrome();
    m_root->sidebar->refresh();
    showPage("overview");
}

MainWindow::~MainWindow()
{
    m_alive->store(false);
    if (m_scanCancel)
        m_scanCancel->store(true);
    if (m_cleanCancel)
        m_cleanCancel->store(true);
    m_scanJob.cancel();
    m_cleanJob.cancel();
    m_settingJob.cancel();
}

void MainWindow::show()
{
    m_window.show();
}

double MainWindow::sidebarWidth() const
{
    return m_sidebarWidth;
}

void MainWindow::setSidebarWidth(double width)
{
    m_sidebarWidth = std::clamp(width, kSidebarMin, kSidebarMax);
    if (m_root)
        m_root->setSidebarWidth(m_sidebarWidth);
}

core::ScanContext MainWindow::freshContext() const
{
    return m_fixedContext ? *m_fixedContext : core::ScanContext::create();
}

const core::Category* MainWindow::category(const std::string& id) const
{
    const auto it = m_categories.find(id);
    return it == m_categories.end() ? nullptr : &it->second;
}

const core::Item* MainWindow::item(const std::string& categoryId, const std::string& itemId) const
{
    const core::Category* cat = category(categoryId);
    if (!cat)
        return nullptr;
    for (const core::Item& entry : cat->items) {
        if (entry.id == itemId)
            return &entry;
    }
    return nullptr;
}

int MainWindow::choiceFor(const std::string& key, const core::Item& item) const
{
    if (item.choices.empty())
        return item.defaultChoice;
    const auto it = m_choices.find(key);
    if (it == m_choices.end() || it->second < 0 || size_t(it->second) >= item.choices.size())
        return item.defaultChoice;
    return it->second;
}

std::pair<int, int> MainWindow::selectionState(const core::Category& cat) const
{
    int selectable = 0;
    int chosen = 0;
    for (const core::Item& entry : cat.items) {
        if (entry.blocked)
            continue;
        ++selectable;
        const auto it = m_selected.find(cat.id + "/" + entry.id);
        if (it != m_selected.end() && it->second)
            ++chosen;
    }
    return {chosen, selectable};
}

uint64_t MainWindow::selectedSize(const std::string& categoryId) const
{
    const core::Category* cat = category(categoryId);
    if (!cat)
        return 0;
    uint64_t total = 0;
    for (const core::Item& entry : cat->items) {
        if (entry.blocked)
            continue;
        const std::string key = cat->id + "/" + entry.id;
        const auto it = m_selected.find(key);
        if (it != m_selected.end() && it->second)
            total += core::itemSize(entry, choiceFor(key, entry));
    }
    return total;
}

uint64_t MainWindow::totalSelectedSize() const
{
    uint64_t total = 0;
    for (const auto& [id, cat] : m_categories)
        total += selectedSize(id);
    return total;
}

std::string MainWindow::selectionWord(const core::Category& cat) const
{
    const auto [chosen, total] = selectionState(cat);
    if (total == 0 || chosen == 0)
        return "not selected";
    if (chosen == total)
        return "all selected";
    return core::humanSize(selectedSize(cat.id)) + " of it selected";
}

void MainWindow::setSelected(const std::string& key, bool value)
{
    m_selected[key] = value;
    updateSelection();
}

void MainWindow::selectWhere(const std::function<bool(const core::Category&, const core::Item&)>& predicate)
{
    for (const auto& [id, cat] : m_categories) {
        for (const core::Item& entry : cat.items)
            m_selected[cat.id + "/" + entry.id] = bool(predicate(cat, entry)) && !entry.blocked;
    }
    updateSelection();
    m_root->syncVisiblePage();
}

void MainWindow::setChoice(const std::string& key, int index)
{
    m_choices[key] = index;
    updateSelection();
    m_root->syncVisiblePage();
}

void MainWindow::toggleCategory(const std::string& categoryId, bool value)
{
    setCategorySelected(categoryId, value);
}

void MainWindow::setCategorySelected(const std::string& categoryId, bool value)
{
    const core::Category* cat = category(categoryId);
    if (!cat)
        return;
    for (const core::Item& entry : cat->items)
        m_selected[cat->id + "/" + entry.id] = value && !entry.blocked;
    updateSelection();
    m_root->syncVisiblePage();
}

void MainWindow::refreshSidebar()
{
    if (m_root)
        m_root->syncSidebar();
}

void MainWindow::refreshChrome()
{
    if (m_root)
        m_root->refreshChrome();
}

void MainWindow::updateSelection()
{
    refreshChrome();
    refreshSidebar();
    m_root->syncVisiblePage();
}

void MainWindow::showPage(const std::string& key)
{
    m_current = key;
    rebuildPage();
}

void MainWindow::goBack()
{
    if (m_current != "overview")
        showPage("overview");
}

void MainWindow::rebuildPage()
{
    m_root->showPage(m_current, m_current);
}

void MainWindow::showMessage(const std::string& text, std::chrono::milliseconds timeout)
{
    if (m_toast)
        m_toast->show(text, timeout);
}

void MainWindow::showAbout()
{
    if (!m_aboutDialog) {
        m_aboutDialog = std::make_unique<AboutDialog>(&m_window);
        m_aboutDialog->setName(version::kName);
        m_aboutDialog->setDescription(std::string(version::description()) + "\nVersion " + version::kVersion
                                      + " · Cutefish Toolkit");
        if (!m_iconPath.empty())
            m_aboutDialog->setIconSource(m_iconPath);
        m_aboutDialog->setLink(version::kWebsite);
        m_aboutDialog->onClosed = [this] {
            std::shared_ptr<AboutDialog> doomed(std::move(m_aboutDialog));
            base::EventLoop::current()->post([doomed] {});
        };
    }
    m_aboutDialog->show();
}

void MainWindow::scanNow()
{
    ++m_generation;
    if (m_scanCancel)
        m_scanCancel->store(true);
    m_scanJob.cancel();
    const core::ScanContext ctx = freshContext();
    m_categories.clear();
    m_selected.clear();
    m_choices.clear();
    m_disks = core::filesystems();
    m_scanning = false;
    const std::vector<core::Category> categories = core::scanAll(ctx);
    for (const core::Category& scanned : categories) {
        core::Category cat = scanned;
        for (const core::Item& entry : cat.items) {
            const std::string key = cat.id + "/" + entry.id;
            m_selected[key] = entry.selectedByDefault && !entry.blocked;
            if (!entry.choices.empty())
                m_choices[key] = entry.defaultChoice;
        }
        m_categories[cat.id] = std::move(cat);
    }
    m_root->sidebar->refresh();
    refreshChrome();
    rebuildPage();
}

void MainWindow::startScan()
{
    startScanFor({});
}

void MainWindow::rescanCategory(const std::string& id)
{
    startScanFor(id);
}

void MainWindow::startScanFor(const std::string& only)
{
    if (m_scanning || m_working)
        return;
    m_scanning = true;
    if (only.empty()) {
        m_categories.clear();
        m_selected.clear();
        m_choices.clear();
    }
    m_disks = core::filesystems();
    refreshSidebar();
    refreshChrome();
    rebuildPage();

    if (m_scanCancel)
        m_scanCancel->store(true);
    m_scanCancel = std::make_shared<std::atomic_bool>(false);
    auto cancel = m_scanCancel;
    auto alive = m_alive;
    const int generation = ++m_generation;
    const core::ScanContext ctx = freshContext();
    const auto loop = cutefish::base::EventLoop::current()->handle();

    auto postCategory = [this, alive, cancel, generation, loop](core::Category cat) {
        if (cancel->load())
            return;
        loop.post([this, alive, generation, cat = std::move(cat)]() mutable {
            if (!alive->load() || generation != m_generation)
                return;
            const std::string id = cat.id;
            onCategory(std::move(cat));
            refreshSidebar();
            refreshChrome();
            if (m_current == id)
                rebuildPage();
            else
                m_root->syncVisiblePage();
        });
    };
    m_scanJob = base::runInThread(
            [ctx, only, cancel, postCategory]() -> bool {
                if (only.empty()) {
                    core::scanAll(ctx, postCategory, [cancel] { return cancel->load(); });
                } else {
                    for (const core::ScannerInfo& scanner : core::scanners()) {
                        if (scanner.id != only)
                            continue;
                        if (!cancel->load())
                            postCategory(core::runScanner(scanner, ctx));
                        break;
                    }
                }
                return true;
            },
            [this, alive, generation](bool) {
                if (!alive->load() || generation != m_generation)
                    return;
                onScanDone();
            });
}

void MainWindow::onCategory(core::Category category)
{
    for (const core::Item& entry : category.items) {
        const std::string key = category.id + "/" + entry.id;
        m_selected[key] = entry.selectedByDefault && !entry.blocked;
        if (!entry.choices.empty())
            m_choices[key] = entry.defaultChoice;
    }
    m_categories[category.id] = std::move(category);
}

void MainWindow::onScanDone()
{
    m_scanning = false;
    refreshSidebar();
    refreshChrome();
    rebuildPage();
}

void MainWindow::progressDialogClosed()
{
    if (m_cleaning)
        return;
    m_working = false;
    m_cleaning = false;
    if (m_scanning) {
        refreshChrome();
        return;
    }
    startScan();
}

void MainWindow::confirmClean()
{
    std::vector<core::Category> categories;
    for (const auto& [id, cat] : m_categories)
        categories.push_back(cat);
    const core::Plan plan = core::buildPlan(categories, m_selected, m_choices);
    if (plan.isEmpty())
        return;
    m_confirmDialog = std::make_unique<ConfirmDialog>(this, plan);
    m_confirmDialog->show();
}

void MainWindow::runClean(const core::Plan& plan)
{
    if (m_working)
        return;
    m_working = true;
    m_cleaning = true;
    refreshChrome();
    m_progressDialog = std::make_unique<ProgressDialog>(this, plan);
    m_progressDialog->show();

    auto alive = m_alive;
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cleanCancel = cancel;
    const auto loop = cutefish::base::EventLoop::current()->handle();
    const core::Plan planCopy = plan;
    m_cleanJob = base::runInThread(
            [this, planCopy, alive, cancel, loop]() -> core::CleanupResult {
                auto log = [this, alive, cancel, loop](const std::string& line) {
                    if (cancel->load())
                        return;
                    loop.post([this, alive, line] {
                        if (!alive->load())
                            return;
                        if (m_progressDialog)
                            m_progressDialog->append(line);
                    });
                };
                return core::execute(planCopy, log);
            },
            [this, alive](core::CleanupResult result) {
                if (!alive->load())
                    return;
                m_cleaning = false;
                if (!m_progressDialog)
                    return;
                if (!m_progressDialog->isShown()) {
                    progressDialogClosed();
                    return;
                }
                m_progressDialog->finish(result.freed, result.errors);
            });
}

void MainWindow::applySetting(const std::string& categoryId, const std::string& settingId,
                              const std::string& value)
{
    if (m_working)
        return;
    const core::Category* cat = category(categoryId);
    if (!cat)
        return;
    const core::Setting* setting = nullptr;
    for (const core::Setting& candidate : cat->settings) {
        if (candidate.id == settingId)
            setting = &candidate;
    }
    if (!setting || setting->param.empty())
        return;
    Value op = Value::object({{"op", setting->op}, {setting->param, value}});
    m_working = true;
    refreshChrome();
    auto alive = m_alive;
    const std::string title = setting->title;
    m_settingJob = base::runInThread(
            [op]() -> core::RootOpsResult { return core::runRootOps({op}, {}); },
            [this, alive, categoryId, title, value](core::RootOpsResult result) {
                if (!alive->load())
                    return;
                m_working = false;
                if (!result.errors.empty()) {
                    showMessage(result.errors.front(), std::chrono::milliseconds(8000));
                } else {
                    showMessage("Saved: " + lower(title) + " → " + value);
                    rescanCategory(categoryId);
                }
                refreshChrome();
            });
}

// ===========================================================================
// Entry point
// ===========================================================================

int runApp(int argc, char** argv)
{
    Application app(argc, argv);
    app.setApplicationId("io.github.cyb3rl00m.SafeDiskCleaner");
    registerGlyphs();

    MainWindow main;
    main.window().onCloseRequested = [&app] { app.quit(); };
    main.show();
    if (::geteuid() == 0) {
        main.showMessage("Don't run this app as root — it would clean root's files instead of yours.",
                         std::chrono::milliseconds(0));
    }
    app.loop().post([&main] { main.startScan(); });
    return app.run();
}

} // namespace views
