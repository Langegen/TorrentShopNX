#pragma once

#include <borealis.hpp>
#include <string>
#include "ThemeManager.hpp"
#include "style/UiTokens.hpp"

namespace ui {

enum class SectionHeaderStyle {
    Primary,
    Secondary,
    Warning,
};

// Suppresses Borealis's default top/bottom cell separator lines around grid/list rows
// so only explicit SectionHeaderCell headers draw horizontal dividers.
template <typename BaseCell>
class NoLineRowCell : public BaseCell {
public:
    void frame(brls::FrameContext* ctx) override {
        this->setLineTop(0.0f);
        this->setLineBottom(0.0f);
        BaseCell::frame(ctx);
    }
};

// Non-focusable section divider with accent bar, title, optional subtitle, right counter, and bottom rule.
class SectionHeaderCell : public brls::RecyclerCell {
public:
    SectionHeaderCell() {
        setFocusable(false);
        setAxis(brls::Axis::COLUMN);
        setJustifyContent(brls::JustifyContent::FLEX_END);
        setPaddingLeft(24.0f);
        setPaddingRight(24.0f);
        setPaddingBottom(6.0f);

        rowBox_ = new brls::Box();
        rowBox_->setFocusable(false);
        rowBox_->setAxis(brls::Axis::ROW);
        rowBox_->setAlignItems(brls::AlignItems::CENTER);
        rowBox_->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        rowBox_->setWidthPercentage(100.0f);
        rowBox_->setPaddingBottom(8.0f);
        rowBox_->setLineBottom(2.0f);

        auto* leftGroup = new brls::Box();
        leftGroup->setFocusable(false);
        leftGroup->setAxis(brls::Axis::ROW);
        leftGroup->setAlignItems(brls::AlignItems::CENTER);
        leftGroup->setShrink(1.0f);

        accentBar_ = new brls::Box();
        accentBar_->setFocusable(false);
        accentBar_->setWidth(4.0f);
        accentBar_->setHeight(22.0f);
        accentBar_->setCornerRadius(2.0f);
        accentBar_->setMarginRight(10.0f);
        accentBar_->setShrink(0.0f);

        titleLabel_ = new brls::Label();
        titleLabel_->setFocusable(false);
        titleLabel_->setFontSize(20.0f);
        titleLabel_->setSingleLine(true);

        subtitleLabel_ = new brls::Label();
        subtitleLabel_->setFocusable(false);
        subtitleLabel_->setFontSize(14.0f);
        subtitleLabel_->setSingleLine(true);
        subtitleLabel_->setMarginLeft(12.0f);
        subtitleLabel_->setShrink(0.0f);
        subtitleLabel_->setVisibility(brls::Visibility::GONE);

        leftGroup->addView(accentBar_);
        leftGroup->addView(titleLabel_);
        leftGroup->addView(subtitleLabel_);

        countLabel_ = new brls::Label();
        countLabel_->setFocusable(false);
        countLabel_->setFontSize(15.0f);
        countLabel_->setSingleLine(true);
        countLabel_->setMarginLeft(16.0f);
        countLabel_->setShrink(0.0f);

        rowBox_->addView(leftGroup);
        rowBox_->addView(countLabel_);
        addView(rowBox_);
    }

    brls::View* getDefaultFocus() override { return nullptr; }

    void frame(brls::FrameContext* ctx) override {
        setLineTop(0.0f);
        setLineBottom(0.0f);
        brls::RecyclerCell::frame(ctx);
    }

    static float preferredHeight(bool hasHeader, bool isFirstSection) {
        if (!hasHeader) return 0.0f;
        return isFirstSection ? 46.0f : 62.0f;
    }

    void configure(const std::string& title,
                   const std::string& rightText,
                   SectionHeaderStyle headerStyle,
                   bool isFirstSection,
                   const std::string& subtitle = "") {
        setPaddingTop(isFirstSection ? 4.0f : 20.0f);

        const NVGcolor accent = ThemeManager::instance().getAccentColor();
        const NVGcolor secondary = style::textSecondary();
        const NVGcolor primary = style::textPrimary();

        switch (headerStyle) {
            case SectionHeaderStyle::Primary:
                accentBar_->setBackgroundColor(accent);
                titleLabel_->setTextColor(primary);
                rowBox_->setLineColor(ThemeManager::instance().getMediumAccentColor());
                break;
            case SectionHeaderStyle::Warning:
                accentBar_->setBackgroundColor(style::stateWarn());
                titleLabel_->setTextColor(primary);
                rowBox_->setLineColor(style::stateWarnBorder());
                break;
            case SectionHeaderStyle::Secondary:
            default:
                accentBar_->setBackgroundColor(secondary);
                titleLabel_->setTextColor(secondary);
                rowBox_->setLineColor(style::cardBorder());
                break;
        }

        titleLabel_->setText(title);

        if (!subtitle.empty()) {
            subtitleLabel_->setText("\xC2\xB7  " + subtitle);
            subtitleLabel_->setTextColor(headerStyle == SectionHeaderStyle::Warning ? style::stateWarn() : secondary);
            subtitleLabel_->setVisibility(brls::Visibility::VISIBLE);
        } else {
            subtitleLabel_->setText("");
            subtitleLabel_->setVisibility(brls::Visibility::GONE);
        }

        countLabel_->setText(rightText);
        countLabel_->setTextColor(secondary);
    }

private:
    brls::Box* rowBox_ = nullptr;
    brls::Box* accentBar_ = nullptr;
    brls::Label* titleLabel_ = nullptr;
    brls::Label* subtitleLabel_ = nullptr;
    brls::Label* countLabel_ = nullptr;
};

} // namespace ui
