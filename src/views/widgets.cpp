// SPDX-License-Identifier: MIT
#include "views/widgets.h"

#include "ui/color_id.h"
#include "ui/icon.h"
#include "ui/keys.h"
#include "ui/painter.h"
#include "ui/path.h"
#include "ui/theme.h"

#include <algorithm>
#include <cmath>

using namespace cutefish::ui;

namespace views {

ColorRecipe textAlpha(double alpha)
{
    return withAlpha(ColorId::Text, alpha);
}

Color textColor(double alpha)
{
    return Theme::current().text.withAlpha(alpha);
}

Color riskColor(core::Risk risk)
{
    switch (risk) {
    case core::Risk::Safe:
        return accent::green;
    case core::Risk::Caution:
        return accent::orange;
    case core::Risk::Review:
        return accent::red;
    }
    return accent::green;
}

Label* addLabel(View* parent, double size, int weight)
{
    auto* label = parent->addChild<Label>();
    if (size > 0)
        label->setFontSize(size);
    if (weight > 0)
        label->setWeight(weight);
    return label;
}

void placeLabel(Label* label, double x, double y, double width, double height)
{
    const double own = std::ceil(label->sizeHint().height);
    label->setGeometry({x, y + std::round((height - own) / 2.0), std::max(0.0, width), own});
}

double labelHeight(Label* label, double width)
{
    return std::ceil(label->heightForWidth(std::max(1.0, width)));
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

void paintCheckbox(Painter& painter, const RectF& rect, bool checked, bool partial, bool enabled)
{
    const Theme& theme = Theme::current();
    if (partial) {
        painter.fillRoundedRect(rect, 6, enabled ? theme.highlight : theme.highlight.withAlpha(0.45));
        painter.fillRoundedRect({rect.x + 5, rect.y + rect.height / 2 - 1.5, rect.width - 10, 3}, 1.5,
                                theme.highlightedText);
        return;
    }
    if (checked) {
        painter.fillRoundedRect(rect, 6, enabled ? theme.highlight : theme.highlight.withAlpha(0.45));
        Path check;
        check.moveTo(rect.x + rect.width * 0.25, rect.y + rect.height * 0.52);
        check.lineTo(rect.x + rect.width * 0.43, rect.y + rect.height * 0.69);
        check.lineTo(rect.x + rect.width * 0.75, rect.y + rect.height * 0.33);
        painter.strokePath(check, theme.highlightedText, 2.0, LineCap::Round, LineJoin::Round);
        return;
    }
    const Color fill = ColorRecipe(ColorId::ToggleBackground).resolve();
    Color border = ColorRecipe(ColorId::ToggleBorder).resolve();
    if (!enabled)
        border = border.withAlpha(0.5);
    painter.drawSmoothRectangle(rect, 6, fill, 1.5, border);
}

// ---------------------------------------------------------------------------
// IconButton
// ---------------------------------------------------------------------------

IconButton::IconButton(const std::string& glyph, double size, double iconSize)
    : m_icon(addChild<Icon>("sdc-" + glyph, iconSize))
    , m_size(size)
{
    setCursorShape(CursorShape::Pointer);
    m_icon->setColor(textAlpha(0.8));
}

void IconButton::layout()
{
    const SizeF hint = m_icon->sizeHint();
    m_icon->setGeometry({std::round((geometry().width - hint.width) / 2),
                         std::round((geometry().height - hint.height) / 2), hint.width, hint.height});
}

void IconButton::paint(Painter& painter)
{
    const RectF rect = localRect();
    if (isEnabled() && (m_hovered || m_pressed))
        painter.fillEllipse(rect, textColor(m_pressed ? 0.14 : 0.08));
    if (hasVisibleFocus())
        painter.strokeRoundedRect(rect, rect.width / 2, Theme::current().highlight, 2);
}

void IconButton::enabledChanged()
{
    m_pressed = false;
    m_icon->setColor(isEnabled() ? textAlpha(0.8) : textAlpha(0.3));
    requestPaint();
}

void IconButton::pointerEnter()
{
    m_hovered = true;
    requestPaint();
}

void IconButton::pointerLeave()
{
    m_hovered = false;
    requestPaint();
}

void IconButton::pointerPress(const PointerEvent& event)
{
    if (event.button != MouseButton::Left || !isEnabled())
        return;
    m_pressed = true;
    requestPaint();
}

void IconButton::pointerRelease(const PointerEvent& event)
{
    if (!m_pressed)
        return;
    m_pressed = false;
    requestPaint();
    if (localRect().contains(event.position) && onClicked)
        onClicked();
}

bool IconButton::keyPress(const KeyEvent& event)
{
    if ((event.key == key::Space || event.key == key::Return) && isEnabled()) {
        if (onClicked)
            onClicked();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

Panel::Panel(std::optional<ColorRecipe> fill, double radius)
    : m_fill(fill ? std::move(fill) : std::optional<ColorRecipe>(ColorRecipe(ColorId::SecondBackground)))
    , m_radius(radius)
{
}

void Panel::setFill(std::optional<ColorRecipe> fill)
{
    m_fill = std::move(fill);
    requestPaint();
}

void Panel::setRadius(double radius)
{
    m_radius = radius;
    requestPaint();
}

void Panel::setClipChildren(bool clip)
{
    setClipsChildren(clip);
    requestLayout();
}

void Panel::layout()
{
    const double radius = m_radius > 0 ? m_radius : Theme::current().bigRadius;
    if (clipsChildren())
        setChildClipRadius(radius);
}

void Panel::paint(Painter& painter)
{
    const double radius = m_radius > 0 ? m_radius : Theme::current().bigRadius;
    if (m_fill)
        painter.fillRoundedRect(localRect(), radius, m_fill->resolve());
}

// ---------------------------------------------------------------------------
// RiskBadge
// ---------------------------------------------------------------------------

RiskBadge::RiskBadge(core::Risk risk)
    : m_risk(risk)
    , m_label(addLabel(this, 11.5, 700))
{
    m_label->setText(core::riskLabel(risk));
    m_label->setColor(ColorRecipe(riskColor(risk)));
}

SizeF RiskBadge::sizeHint() const
{
    const SizeF text = m_label->sizeHint();
    return {std::ceil(text.width) + 20, 24};
}

void RiskBadge::layout()
{
    const SizeF hint = m_label->sizeHint();
    m_label->setGeometry({std::round((geometry().width - hint.width) / 2),
                          std::round((geometry().height - hint.height) / 2), hint.width, hint.height});
}

void RiskBadge::paint(Painter& painter)
{
    painter.fillRoundedRect(localRect(), geometry().height / 2, riskColor(m_risk).withAlpha(0.16));
}

// ---------------------------------------------------------------------------
// NoticeCard
// ---------------------------------------------------------------------------

NoticeCard::NoticeCard(const std::string& text, bool warning)
    : m_warning(warning)
    , m_icon(addChild<Icon>(warning ? "sdc-warning" : "sdc-info", 18))
    , m_label(addLabel(this, 0))
{
    m_icon->setColor(ColorRecipe(warning ? accent::orange : Theme::current().highlight));
    if (!warning)
        m_label->setColor(textAlpha(0.8));
    m_label->setText(text);
    m_label->setWrap(true);
    m_label->setWrapAnywhere(true);
}

double NoticeCard::heightForWidth(double width) const
{
    const double labelWidth = std::max(40.0, width - 14 - 14 - 18 - 10);
    return 13 + std::max(18.0, labelHeight(m_label, labelWidth)) + 13;
}

SizeF NoticeCard::sizeHint() const
{
    return {0, heightForWidth(560)};
}

void NoticeCard::layout()
{
    const double width = geometry().width;
    const double labelX = 14 + 18 + 10;
    const double labelW = std::max(40.0, width - labelX - 14);
    const double labelH = labelHeight(m_label, labelW);
    m_label->setGeometry({labelX, 13, labelW, labelH});
    m_icon->setGeometry({14, std::round(13 + (std::min(labelH, 18.0) - 18) / 2 + 1), 18, 18});
}

void NoticeCard::paint(Painter& painter)
{
    const Theme& theme = Theme::current();
    if (m_warning)
        painter.fillRoundedRect(localRect(), theme.bigRadius, accent::orange.withAlpha(theme.darkMode ? 0.20 : 0.13));
    else
        painter.fillRoundedRect(localRect(), theme.bigRadius, theme.secondBackground);
}

} // namespace views
