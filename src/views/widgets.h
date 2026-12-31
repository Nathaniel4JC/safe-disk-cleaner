// SPDX-License-Identifier: MIT
#pragma once

#include "core/model.h"

#include "ui/color_mixer.h"
#include "ui/geometry.h"
#include "ui/label.h"
#include "ui/view.h"

#include <functional>
#include <optional>
#include <string>

namespace cutefish::ui {
class Icon;
class Painter;
} // namespace cutefish::ui

namespace views {

cutefish::ui::ColorRecipe textAlpha(double alpha);
cutefish::ui::Color textColor(double alpha);
cutefish::ui::Color riskColor(core::Risk risk);

cutefish::ui::Label* addLabel(cutefish::ui::View* parent, double size = 0, int weight = 0);
// Centres a single-line label vertically in a strip.
void placeLabel(cutefish::ui::Label* label, double x, double y, double width, double height);
double labelHeight(cutefish::ui::Label* label, double width);

std::string lower(std::string text);

// The rounded check box both lists draw: checked, partly checked or empty.
void paintCheckbox(cutefish::ui::Painter& painter, const cutefish::ui::RectF& rect, bool checked, bool partial,
                   bool enabled);

// A rounded card that paints its own background and holds child views.
class Panel : public cutefish::ui::View
{
public:
    explicit Panel(std::optional<cutefish::ui::ColorRecipe> fill = std::nullopt, double radius = 0);

    void setFill(std::optional<cutefish::ui::ColorRecipe> fill);
    void setRadius(double radius);
    void setClipChildren(bool clip);

protected:
    void layout() override;
    void paint(cutefish::ui::Painter& painter) override;

private:
    std::optional<cutefish::ui::ColorRecipe> m_fill;
    double m_radius;
};

// The little pill that says Safe / Usually safe / Review first.
class RiskBadge : public cutefish::ui::View
{
public:
    explicit RiskBadge(core::Risk risk);

    cutefish::ui::SizeF sizeHint() const override;

protected:
    void layout() override;
    void paint(cutefish::ui::Painter& painter) override;

private:
    core::Risk m_risk;
    cutefish::ui::Label* m_label;
};

// A tinted card with an icon and wrapped text: warnings and tips.
class NoticeCard : public cutefish::ui::View
{
public:
    NoticeCard(const std::string& text, bool warning);

    cutefish::ui::SizeF sizeHint() const override;
    double heightForWidth(double width) const override;

protected:
    void layout() override;
    void paint(cutefish::ui::Painter& painter) override;

private:
    bool m_warning;
    cutefish::ui::Icon* m_icon;
    cutefish::ui::Label* m_label;
};

} // namespace views
