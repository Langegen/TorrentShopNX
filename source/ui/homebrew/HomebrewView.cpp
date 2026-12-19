#include "HomebrewView.hpp"

#include "HomebrewDetailView.hpp"
#include "HomebrewGlue.hpp"
#include "SysmodulesView.hpp"
#include "../EmptyState.hpp"
#include "../HubComponents.hpp"
#include "../SectionHeaderCell.hpp"
#include "../SectionTabBar.hpp"
#include "../ThemeManager.hpp"
#include "../VirtualKeyboard.hpp"
#include "../style/HeaderHints.hpp"
#include "../style/UiTokens.hpp"
#include "../../catalog/search_matcher.hpp"

#include <algorithm>

using namespace brls::literals;

namespace ui {

namespace {

constexpr float kSidebarWidth = 308.0f;
constexpr float kCardWidth    = 204.0f;
constexpr float kCardHeight   = 182.0f;
constexpr float kBannerWidth  = 192.0f;
constexpr float kBannerHeight = 114.0f;
constexpr float kRowHeight    = 198.0f;

homebrew::Category s_sessionCategory = homebrew::Category::All;
homebrew::SortMode s_sessionSort = homebrew::SortMode::Popular;
std::string s_sessionQuery;

const char* categoryKey(homebrew::Category c) {
    switch (c) {
        case homebrew::Category::All: return "app/homebrew/cat_all";
        case homebrew::Category::Apps: return "app/homebrew/cat_apps";
        case homebrew::Category::Games: return "app/homebrew/cat_games";
        case homebrew::Category::Emulators: return "app/homebrew/cat_emus";
        case homebrew::Category::Overlays: return "app/homebrew/cat_overlays";
        case homebrew::Category::Sysmodules: return "app/homebrew/cat_sysmodules";
        case homebrew::Category::Themes: return "app/homebrew/cat_themes";
        case homebrew::Category::Installed: return "app/homebrew/cat_installed";
        case homebrew::Category::Count: break;
    }
    return "";
}

std::string categoryIconId(homebrew::Category c) {
    switch (c) {
        case homebrew::Category::All: return "hb_all";
        case homebrew::Category::Apps: return "hb_apps";
        case homebrew::Category::Games: return "hb_games";
        case homebrew::Category::Emulators: return "hb_emus";
        case homebrew::Category::Overlays: return "hb_overlays";
        case homebrew::Category::Sysmodules: return "hb_sysmodules";
        case homebrew::Category::Themes: return "hb_themes";
        case homebrew::Category::Installed: return "hb_installed";
        case homebrew::Category::Count: break;
    }
    return "hb_all";
}

NVGcolor categoryColor(homebrew::Category c) {
    switch (c) {
        case homebrew::Category::All: return ThemeManager::instance().getAccentColor();
        case homebrew::Category::Apps: return nvgRGB(2, 132, 199);
        case homebrew::Category::Games: return nvgRGB(225, 29, 72);
        case homebrew::Category::Emulators: return nvgRGB(124, 58, 237);
        case homebrew::Category::Overlays: return nvgRGB(13, 148, 136);
        case homebrew::Category::Sysmodules: return nvgRGB(217, 119, 6);
        case homebrew::Category::Themes: return nvgRGB(192, 38, 211);
        case homebrew::Category::Installed: return nvgRGB(22, 163, 74);
        case homebrew::Category::Count: break;
    }
    return ThemeManager::instance().getAccentColor();
}

const char* sortKey(homebrew::SortMode s) {
    switch (s) {
        case homebrew::SortMode::Popular: return "app/homebrew/sort_popular";
        case homebrew::SortMode::Updated: return "app/homebrew/sort_updated";
        case homebrew::SortMode::Size:    return "app/homebrew/sort_size";
        case homebrew::SortMode::Name:    return "app/homebrew/sort_name";
        case homebrew::SortMode::Count: break;
    }
    return "";
}

void setCardBadge(brls::Label* badge, const homebrew::ViewItem& it) {
    std::string text;
    NVGcolor bg = nvgRGB(0, 0, 0);
    if (it.status == homebrew::Status::UpdateAvailable) {
        text = "app/homebrew/badge_update"_i18n;
        bg = nvgRGB(214, 120, 0);
    } else if (it.status == homebrew::Status::Installed) {
        text = "app/homebrew/badge_installed"_i18n;
        bg = nvgRGB(30, 140, 80);
    } else if (it.is_new) {
        text = "app/homebrew/badge_new"_i18n;
        bg = ThemeManager::instance().getAccentColor();
    }
    if (text.empty()) {
        badge->setVisibility(brls::Visibility::GONE);
        return;
    }
    badge->setText("  " + text + "  ");
    badge->setBackgroundColor(bg);
    badge->setTextColor(hb::textOn(bg));
    badge->setVisibility(brls::Visibility::VISIBLE);
}

class ToolbarActionPill : public brls::Box {
public:
    ToolbarActionPill(const std::string& label, std::function<void()> onClick, std::function<void()> onBack) {
        this->setFocusable(true);
        this->setHideHighlight(true);
        this->setHeight(32.0f);
        this->setPadding(0.0f, 14.0f, 0.0f, 14.0f);
        this->setCornerRadius(16.0f);
        this->setAlignItems(brls::AlignItems::CENTER);
        this->setJustifyContent(brls::JustifyContent::CENTER);
        this->setShrink(0.0f);

        lbl_ = new brls::Label();
        lbl_->setFontSize(style::kFontCaption);
        lbl_->setSingleLine(true);
        lbl_->setIsWrapping(false);
        lbl_->setMaxLines(1);
        lbl_->setAutoAnimate(false);
        lbl_->setText(label);
        this->addView(lbl_);

        this->registerClickAction([onClick](brls::View*) {
            if (onClick) onClick();
            return true;
        });
        if (onBack) {
            this->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [onBack](brls::View*) {
                onBack();
                return true;
            });
        }
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const NVGcolor accent = ThemeManager::instance().getAccentColor();
        const NVGcolor bg = isFocused() ? accent : hubWithAlpha(accent, style::isLight() ? 36 : 48);
        const NVGcolor fg = isFocused() ? hb::textOn(accent) : style::textAccent();

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 16.0f);
        nvgFillColor(vg, this->a(bg));
        nvgFill(vg);

        if (isFocused()) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, width, height, 16.0f);
            nvgStrokeColor(vg, this->a(nvgRGBA(255, 255, 255, 190)));
            nvgStrokeWidth(vg, 2.0f);
            nvgStroke(vg);
        }
        if (lbl_) lbl_->setTextColor(fg);
        Box::draw(vg, x, y, width, height, style, ctx);
    }

private:
    brls::Label* lbl_ = nullptr;
};

}  // namespace

// ---------------------------------------------------------------------------
// HomebrewCardBox
// ---------------------------------------------------------------------------

HomebrewCardBox::HomebrewCardBox() {
    setAxis(brls::Axis::COLUMN);
    setWidth(kCardWidth);
    setHeight(kCardHeight);
    setPadding(6.0f, 6.0f, 6.0f, 6.0f);
    setCornerRadius(style::kRadiusCard);
    setAlignItems(brls::AlignItems::CENTER);
    setFocusable(true);
    setHideHighlight(true);

    auto* iconBox = new brls::Box();
    iconBox->setWidth(kBannerWidth);
    iconBox->setHeight(kBannerHeight);
    iconBox->setCornerRadius(style::kRadiusCover);
    iconBox->setBackgroundColor(style::isLight()
        ? nvgRGBA(224, 230, 238, 255)
        : nvgRGBA(255, 255, 255, 22));
    iconBox->setBorderThickness(1.0f);
    iconBox->setBorderColor(style::isLight()
        ? nvgRGBA(15, 23, 42, 20)
        : nvgRGBA(255, 255, 255, 28));

    icon = new brls::Image();
    icon->setWidth(kBannerWidth);
    icon->setHeight(kBannerHeight);
    icon->setCornerRadius(style::kRadiusCover);
    icon->setScalingType(brls::ImageScalingType::FIT);
    iconBox->addView(icon);

    badge = new brls::Label();
    badge->setFontSize(12.0f);
    badge->setTextColor(nvgRGB(255, 255, 255));
    badge->setCornerRadius(style::kRadiusChip);
    badge->setSingleLine(true);
    badge->setIsWrapping(false);
    badge->setMaxLines(1);
    badge->setAutoAnimate(false);
    badge->setPositionType(brls::PositionType::ABSOLUTE);
    badge->setPositionTop(6.0f);
    badge->setPositionRight(6.0f);
    badge->setVisibility(brls::Visibility::GONE);
    iconBox->addView(badge);
    addView(iconBox);

    title = new brls::Label();
    title->setWidth(kBannerWidth);
    title->setMaxWidth(kBannerWidth);
    title->setMarginTop(8.0f);
    title->setFontSize(style::kFontSub);
    title->setSingleLine(true);
    title->setIsWrapping(false);
    title->setMaxLines(1);
    title->setAutoAnimate(false);
    title->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    title->setTextColor(style::textPrimary());
    addView(title);

    sub = new brls::Label();
    sub->setWidth(kBannerWidth);
    sub->setMaxWidth(kBannerWidth);
    sub->setMarginTop(2.0f);
    sub->setFontSize(style::kFontCaption);
    sub->setTextColor(style::textSecondary());
    sub->setSingleLine(true);
    sub->setIsWrapping(false);
    sub->setMaxLines(1);
    sub->setAutoAnimate(false);
    sub->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    addView(sub);
}

void HomebrewCardBox::onFocusGained() {
    Box::onFocusGained();
    if (title) {
        title->setAnimated(true);
        title->setTextColor(style::textAccent());
    }
}

void HomebrewCardBox::onFocusLost() {
    Box::onFocusLost();
    if (title) {
        title->setAnimated(false);
        title->setTextColor(style::textPrimary());
    }
}

void HomebrewCardBox::draw(NVGcontext* vg, float x, float y, float width, float height,
                           brls::Style style, brls::FrameContext* ctx) {
    const float targetScale = isFocused() ? style::kFocusScale : 1.0f;
    scale_ += (targetScale - scale_) * 0.24f;
    const float targetGlow = isFocused() ? 1.0f : 0.0f;
    glow_ += (targetGlow - glow_) * 0.24f;

    const float cx = x + width * 0.5f;
    const float cy = y + height * 0.5f;

    nvgSave(vg);
    nvgTranslate(vg, cx, cy);
    nvgScale(vg, scale_, scale_);
    nvgTranslate(vg, -cx, -cy);

    NVGpaint baseShadow = nvgBoxGradient(
        vg, x + 1.0f, y + 4.0f, width - 2.0f, height, style::kRadiusCard, 10.0f,
        this->a(nvgRGBA(15, 23, 42, style::isLight() ? 24 : 85)),
        this->a(nvgRGBA(15, 23, 42, 0)));
    nvgBeginPath(vg);
    nvgRect(vg, x - 10.0f, y - 4.0f, width + 20.0f, height + 20.0f);
    nvgFillPaint(vg, baseShadow);
    nvgFill(vg);

    const NVGcolor accent = ThemeManager::instance().getAccentColor();
    if (glow_ > 0.01f) {
        NVGpaint glowPaint = nvgBoxGradient(
            vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f,
            style::kRadiusCard, 8.0f,
            this->a(hubWithAlpha(accent, static_cast<unsigned char>(90.0f * glow_))),
            this->a(hubWithAlpha(accent, 0)));
        nvgBeginPath(vg);
        nvgRect(vg, x - 12.0f, y - 12.0f, width + 24.0f, height + 24.0f);
        nvgFillPaint(vg, glowPaint);
        nvgFill(vg);
    }

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
    nvgFillColor(vg, this->a(style::cardBg()));
    nvgFill(vg);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
    if (glow_ > 0.01f) {
        nvgStrokeColor(vg, this->a(hubWithAlpha(accent, static_cast<unsigned char>(255.0f * glow_))));
        nvgStrokeWidth(vg, 2.5f);
    } else {
        nvgStrokeColor(vg, this->a(style::cardBorder()));
        nvgStrokeWidth(vg, 1.0f);
    }
    nvgStroke(vg);

    Box::draw(vg, x, y, width, height, style, ctx);
    nvgRestore(vg);
}

// ---------------------------------------------------------------------------
// Row of 4 cards
// ---------------------------------------------------------------------------

int HomebrewRowCell::s_lastFocusedColumn = 0;

HomebrewRowCell::HomebrewRowCell() : imageToken(std::make_shared<bool>(true)) {
    setAxis(brls::Axis::ROW);
    setJustifyContent(brls::JustifyContent::FLEX_START);
    setAlignItems(brls::AlignItems::FLEX_START);
    setHeight(kRowHeight);
    setPaddingTop(8.0f);
    setPaddingLeft(10.0f);

    for (int i = 0; i < kColumns; ++i) {
        cards[i] = new HomebrewCardBox();
        if (i + 1 < kColumns) cards[i]->setMarginRight(12.0f);
        addView(cards[i]);
    }
}

HomebrewRowCell* HomebrewRowCell::create() { return new HomebrewRowCell(); }

HomebrewRowCell::~HomebrewRowCell() {
    if (imageToken) *imageToken = false;
}

void HomebrewRowCell::prepareForReuse() {
    brls::RecyclerCell::prepareForReuse();
    if (imageToken) *imageToken = false;
    imageToken = std::make_shared<bool>(true);
    for (auto* c : cards) {
        if (!c) continue;
        if (c->isFocused()) c->onFocusLost();
        c->setHighlighted(false);
        c->setHighlightProgress(0.0f);
        if (c->title) c->title->setAnimated(false);
        if (c->icon) c->icon->clear();
        if (c->badge) c->badge->setVisibility(brls::Visibility::GONE);
    }
}

void HomebrewRowCell::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                           brls::FrameContext* ctx) {
    setLineTop(0.0f);
    setLineBottom(0.0f);
    brls::RecyclerCell::draw(vg, x, y, width, height, style, ctx);
}

brls::View* HomebrewRowCell::getDefaultFocus() {
    for (int i = std::min(s_lastFocusedColumn, kColumns - 1); i >= 0; --i)
        if (cards[i] && cards[i]->getVisibility() == brls::Visibility::VISIBLE) return cards[i];
    return cards[0];
}

// ---------------------------------------------------------------------------
// Data source
// ---------------------------------------------------------------------------

class HomebrewPane::DataSource : public brls::RecyclerDataSource {
public:
    explicit DataSource(HomebrewPane* v) : view_(v) {}
    int numberOfSections(brls::RecyclerFrame*) override {
        return std::max(1, static_cast<int>(view_->sections_.size()));
    }
    int numberOfRows(brls::RecyclerFrame*, int section) override {
        if (section < 0 || section >= static_cast<int>(view_->sections_.size())) return 0;
        const auto& items = view_->sections_[static_cast<size_t>(section)].items;
        return static_cast<int>((items.size() + HomebrewRowCell::kColumns - 1) / HomebrewRowCell::kColumns);
    }
    std::string titleForHeader(brls::RecyclerFrame*, int section) override {
        if (section < 0 || section >= static_cast<int>(view_->sections_.size())) return "";
        return view_->sections_[static_cast<size_t>(section)].title;
    }
    float heightForHeader(brls::RecyclerFrame* r, int section) override {
        const std::string title = titleForHeader(r, section);
        return SectionHeaderCell::preferredHeight(!title.empty(), section == 0);
    }
    brls::RecyclerCell* cellForHeader(brls::RecyclerFrame* recycler, int section) override {
        auto* header = dynamic_cast<SectionHeaderCell*>(recycler->dequeueReusableCell("SectionHeader"));
        if (!header) header = new SectionHeaderCell();
        const std::string title = titleForHeader(recycler, section);
        if (!title.empty() && section >= 0 && section < static_cast<int>(view_->sections_.size())) {
            const auto& sec = view_->sections_[static_cast<size_t>(section)];
            header->configure(sec.title, std::to_string(sec.items.size()), sec.style, section == 0, sec.subtitle);
            header->setVisibility(brls::Visibility::VISIBLE);
            header->setHeight(heightForHeader(recycler, section));
        } else {
            header->setVisibility(brls::Visibility::GONE);
            header->setHeight(0.0f);
        }
        return header;
    }
    float heightForRow(brls::RecyclerFrame*, brls::IndexPath) override { return kRowHeight; }

    brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override {
        auto* cell = static_cast<HomebrewRowCell*>(recycler->dequeueReusableCell("Row"));
        if (cell->imageToken) *(cell->imageToken) = false;
        cell->imageToken = std::make_shared<bool>(true);

        const int row = index.row;
        int globalRow = row;
        for (size_t s = 0; s < index.section && s < view_->sections_.size(); ++s) {
            globalRow += static_cast<int>((view_->sections_[s].items.size() + HomebrewRowCell::kColumns - 1) / HomebrewRowCell::kColumns);
        }
        const std::vector<homebrew::ViewItem>* secItems =
            (index.section < view_->sections_.size()) ? &view_->sections_[index.section].items : nullptr;

        auto packages = view_->packages_;
        brls::View* sidebarFocus = nullptr;
        auto itRow = view_->categoryRows_.find(static_cast<int>(view_->category_));
        if (itRow != view_->categoryRows_.end()) sidebarFocus = itRow->second;

        for (int i = 0; i < HomebrewRowCell::kColumns; ++i) {
            HomebrewCardBox* c = cell->cards[i];
            const size_t idx = static_cast<size_t>(row) * HomebrewRowCell::kColumns + i;
            c->getFocusEvent()->clear();
            c->getFocusLostEvent()->clear();
            if (!secItems || idx >= secItems->size()) {
                c->setVisibility(brls::Visibility::INVISIBLE);
                c->setFocusable(false);
                c->registerClickAction([](brls::View*) { return false; });
                continue;
            }
            const homebrew::ViewItem it = (*secItems)[idx];
            const homebrew::Package& p = *it.pkg;
            c->setVisibility(brls::Visibility::VISIBLE);
            c->setFocusable(true);
            c->title->setTextColor(style::textPrimary());
            c->title->setText(p.title);
            std::string sub = p.author;
            if (!p.version.empty()) sub += (sub.empty() ? "" : " · ") + p.version;
            c->sub->setTextColor(style::textSecondary());
            c->sub->setText(sub);
            setCardBadge(c->badge, it);
            hb::loadImage(c->icon, p.icon_url, cell->imageToken, false, globalRow, i);

            const std::string name = p.name;
            HomebrewPane* view = view_;
            c->getFocusEvent()->subscribe([i, view, name](brls::View*) {
                HomebrewRowCell::s_lastFocusedColumn = i;
                view->focusedName_ = name;
            });
            c->registerClickAction([name, packages](brls::View*) {
                hb::haptic(2);
                for (const auto& pkg : *packages)
                    if (pkg.name == name) {
                        brls::Application::pushActivity(new HomebrewDetailView(pkg));
                        break;
                    }
                return true;
            });
            c->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [view](brls::View*) {
                view->returnFocusToSidebar();
                return true;
            });
            brls::View* leftTarget = (i == 0) ? sidebarFocus : static_cast<brls::View*>(cell->cards[i - 1]);
            if (leftTarget) {
                c->setCustomNavigationRoute(brls::FocusDirection::LEFT, leftTarget);
            }
        }
        return cell;
    }

private:
    HomebrewPane* view_;
};

// ---------------------------------------------------------------------------
// HomebrewPane
// ---------------------------------------------------------------------------

HomebrewPane::HomebrewPane(HubHostCallbacks callbacks)
    : HubTabPane(std::move(callbacks)),
      category_(s_sessionCategory),
      sort_(s_sessionSort),
      query_(s_sessionQuery),
      alive_(std::make_shared<std::atomic<bool>>(true)) {
    sidebarPanel_ = new HubSidebarPanel(kSidebarWidth);
    sidebarPanel_->setMarginRight(20.0f);
    this->addView(sidebarPanel_);

    rightCol_ = new brls::Box();
    rightCol_->setAxis(brls::Axis::COLUMN);
    rightCol_->setHeightPercentage(100.0f);
    rightCol_->setGrow(1.0f);
    rightCol_->setShrink(1.0f);

    toolbarBox_ = new brls::Box();
    toolbarBox_->setAxis(brls::Axis::ROW);
    toolbarBox_->setAlignItems(brls::AlignItems::CENTER);
    toolbarBox_->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    toolbarBox_->setWidthPercentage(100.0f);
    toolbarBox_->setHeight(36.0f);
    toolbarBox_->setPaddingLeft(10.0f);
    toolbarBox_->setMarginBottom(6.0f);

    toolbarTitleSlot_ = new brls::Box();
    toolbarTitleSlot_->setAxis(brls::Axis::ROW);
    toolbarTitleSlot_->setAlignItems(brls::AlignItems::CENTER);
    toolbarTitleSlot_->setGrow(1.0f);
    toolbarTitleSlot_->setShrink(1.0f);
    toolbarBox_->addView(toolbarTitleSlot_);

    toolbarActionsSlot_ = new brls::Box();
    toolbarActionsSlot_->setAxis(brls::Axis::ROW);
    toolbarActionsSlot_->setAlignItems(brls::AlignItems::CENTER);
    toolbarActionsSlot_->setShrink(0.0f);
    toolbarBox_->addView(toolbarActionsSlot_);
    rightCol_->addView(toolbarBox_);

    emptyHolder_ = new brls::Box();
    emptyHolder_->setAxis(brls::Axis::COLUMN);
    emptyHolder_->setHeight(0.0f);
    emptyHolder_->setGrow(1.0f);
    emptyHolder_->setShrink(1.0f);
    emptyHolder_->setVisibility(brls::Visibility::GONE);
    emptyState_ = new EmptyState();
    emptyState_->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        returnFocusToSidebar();
        return true;
    });
    emptyHolder_->addView(emptyState_);
    rightCol_->addView(emptyHolder_);

    recycler_ = new brls::RecyclerFrame();
    recycler_->setWidthPercentage(100.0f);
    recycler_->setHeight(0.0f);
    recycler_->setGrow(1.0f);
    recycler_->setShrink(1.0f);
    recycler_->setPaddingTop(2.0f);
    recycler_->setPaddingBottom(12.0f);
    recycler_->setPaddingRight(14.0f);
    recycler_->registerCell("Row", []() { return HomebrewRowCell::create(); });
    recycler_->registerCell("SectionHeader", []() { return new SectionHeaderCell(); });
    recycler_->estimatedRowHeight = kRowHeight;
    recycler_->setDataSource(new DataSource(this));
    rightCol_->addView(recycler_);

    this->addView(rightCol_);

    buildSidebar();
    updateToolbar();
    loadCatalog(false);
}

HomebrewPane::~HomebrewPane() {
    alive_->store(false);
}

void HomebrewPane::buildSidebar() {
    if (!sidebarPanel_ || !sidebarPanel_->list()) return;
    brls::Box* list = sidebarPanel_->list();

    const bool hadFocus = hubIsDescendantOf(brls::Application::getCurrentFocus(), sidebarPanel_);
    if (hadFocus) brls::Application::giveFocus(nullptr);

    list->clearViews();
    categoryRows_.clear();
    sysmodulesRow_ = nullptr;
    sidebarOrder_.clear();

    list->addView(makeSidebarSectionHeader("app/homebrew/sec_catalog"_i18n));

    const homebrew::Category catalogCats[] = {
        homebrew::Category::All,
        homebrew::Category::Apps,
        homebrew::Category::Games,
        homebrew::Category::Emulators,
        homebrew::Category::Overlays,
        homebrew::Category::Sysmodules,
        homebrew::Category::Themes,
    };

    auto makeCatRow = [&](homebrew::Category cat, bool isMain) {
        const int idx = static_cast<int>(cat);
        std::string cnt = counts_[idx] > 0 ? std::to_string(counts_[idx]) : "—";
        auto* row = new HubSidebarRow(
            categoryIconId(cat),
            brls::getStr(categoryKey(cat)),
            cnt,
            categoryColor(cat),
            isMain,
            [this, cat]() { setCategory(cat); },
            [this]() {
                if (recycler_ && recycler_->getVisibility() == brls::Visibility::VISIBLE) {
                    brls::Application::giveFocus(recycler_);
                } else if (emptyState_ && emptyHolder_->getVisibility() == brls::Visibility::VISIBLE) {
                    brls::Application::giveFocus(emptyState_->actionView());
                }
            },
            [this, cat]() { setCategory(cat); }
        );
        row->setSelected(cat == category_);
        categoryRows_[idx] = row;
        sidebarOrder_.push_back(row);
        list->addView(row);
    };

    for (homebrew::Category cat : catalogCats) {
        makeCatRow(cat, cat == homebrew::Category::All);
    }

    list->addView(makeSidebarDivider());
    list->addView(makeSidebarSectionHeader("app/homebrew/sec_on_console"_i18n));

    makeCatRow(homebrew::Category::Installed, false);

    // Direct entry for System Modules manager (accessible regardless of current filter)
    sysmodulesRow_ = new HubSidebarRow(
        "hb_manage_sysmodules",
        "app/homebrew/sysmodules_manage"_i18n,
        "→",
        nvgRGB(217, 119, 6),
        false,
        []() {},
        []() {
            hb::haptic(2);
            brls::Application::pushActivity(new SysmodulesView());
        },
        []() {
            hb::haptic(2);
            brls::Application::pushActivity(new SysmodulesView());
        }
    );
    sidebarOrder_.push_back(sysmodulesRow_);
    list->addView(sysmodulesRow_);

    updateSidebarCounts();
    updateNavigationRoutes();

    if (hadFocus) {
        returnFocusToSidebar();
    }
}

void HomebrewPane::updateSidebarCounts() {
    const int updates = homebrew::Catalog::instance().updatesAvailable();
    for (auto& [idx, row] : categoryRows_) {
        if (!row) continue;
        const auto cat = static_cast<homebrew::Category>(idx);
        row->setSelected(cat == category_);
        row->setCountText(packages_ ? std::to_string(counts_[idx]) : "—");
        if (cat == homebrew::Category::Installed) {
            if (updates > 0) {
                row->setBadge("↑" + std::to_string(updates), nvgRGB(214, 120, 0), nvgRGB(255, 255, 255));
            } else {
                row->setBadge("", nvgRGBA(0, 0, 0, 0), nvgRGB(255, 255, 255));
            }
        }
    }
    notifyHomebrewBadgeChanged(updates);
}

void HomebrewPane::updateToolbar() {
    if (!toolbarTitleSlot_ || !toolbarActionsSlot_) return;
    toolbarTitleSlot_->clearViews();

    const bool hadFocusOnBtn = (updateAllBtn_ != nullptr && brls::Application::getCurrentFocus() == updateAllBtn_);
    if (hadFocusOnBtn) returnFocusToSidebar();
    updateAllBtn_ = nullptr;
    toolbarActionsSlot_->clearViews();

    std::string catTitle = brls::getStr(categoryKey(category_));
    if (packages_) {
        catTitle += " · " + std::to_string(items_.size());
    }
    toolbarTitleSlot_->addView(makeHubSectionHeading(catTitle, categoryColor(category_)));

    if (!query_.empty()) {
        toolbarActionsSlot_->addView(makeStatusChip("«" + query_ + "»", ChipTone::Accent, 8.0f));
    }
    toolbarActionsSlot_->addView(makeStatusChip(brls::getStr(sortKey(sort_)), ChipTone::Neutral, 8.0f));

    const int updates = homebrew::Catalog::instance().updatesAvailable();
    if (updates > 0 && !updatingAll_) {
        auto* btn = new ToolbarActionPill(
            brls::getStr("app/homebrew/update_all", std::to_string(updates)),
            [this]() { updateAll(); },
            [this]() { returnFocusToSidebar(); }
        );
        btn->setMarginLeft(10.0f);
        updateAllBtn_ = btn;
        toolbarActionsSlot_->addView(btn);
    }
    updateNavigationRoutes();
}

void HomebrewPane::updateNavigationRoutes() {
    brls::View* rightTarget = nullptr;
    if (recycler_ && recycler_->getVisibility() == brls::Visibility::VISIBLE) {
        rightTarget = recycler_;
    } else if (emptyState_ && emptyHolder_ && emptyHolder_->getVisibility() == brls::Visibility::VISIBLE) {
        rightTarget = emptyState_->actionView();
    }

    for (size_t i = 0; i < sidebarOrder_.size(); ++i) {
        HubSidebarRow* row = sidebarOrder_[i];
        if (!row) continue;
        row->setCustomNavigationRoute(brls::FocusDirection::UP,
            (i > 0) ? static_cast<brls::View*>(sidebarOrder_[i - 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::DOWN,
            (i + 1 < sidebarOrder_.size()) ? static_cast<brls::View*>(sidebarOrder_[i + 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::LEFT, nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::RIGHT,
            (row == sysmodulesRow_) ? nullptr : rightTarget);
    }

    if (updateAllBtn_) {
        auto itRow = categoryRows_.find(static_cast<int>(category_));
        brls::View* activeSidebar = (itRow != categoryRows_.end()) ? static_cast<brls::View*>(itRow->second) : nullptr;
        updateAllBtn_->setCustomNavigationRoute(brls::FocusDirection::LEFT, activeSidebar);
        updateAllBtn_->setCustomNavigationRoute(brls::FocusDirection::DOWN, rightTarget);
    }

    if (emptyState_ && emptyState_->actionView() && emptyState_->actionView()->isFocusable()) {
        auto itRow = categoryRows_.find(static_cast<int>(category_));
        brls::View* activeSidebar = (itRow != categoryRows_.end()) ? static_cast<brls::View*>(itRow->second) : nullptr;
        emptyState_->actionView()->setCustomNavigationRoute(brls::FocusDirection::LEFT, activeSidebar);
    }
}

void HomebrewPane::returnFocusToSidebar() {
    auto it = categoryRows_.find(static_cast<int>(category_));
    if (it != categoryRows_.end() && it->second) {
        brls::Application::giveFocus(it->second);
    } else if (!sidebarOrder_.empty()) {
        brls::Application::giveFocus(sidebarOrder_[0]);
    }
}

brls::View* HomebrewPane::defaultFocusView() {
    auto it = categoryRows_.find(static_cast<int>(category_));
    if (it != categoryRows_.end() && it->second) return it->second;
    return sidebarOrder_.empty() ? nullptr : sidebarOrder_[0];
}

void HomebrewPane::onActivated() {
    hb::rememberSection("homebrew");
    if (homebrew::Catalog::instance().generation() != seenGeneration_) {
        rebuild(true);
    } else {
        updateSidebarCounts();
        notifyMetaChanged();
    }
}

void HomebrewPane::onResumePane() {
    if (homebrew::Catalog::instance().generation() == seenGeneration_) return;
    auto alive = alive_;
    brls::sync([this, alive]() {
        if (alive->load()) rebuild(true);
    });
}

void HomebrewPane::onThemeChanged() {
    if (sidebarPanel_) sidebarPanel_->applyTheme();
    buildSidebar();
    updateToolbar();
    if (recycler_ && recycler_->getVisibility() == brls::Visibility::VISIBLE) {
        recycler_->reloadData();
    }
}

std::string HomebrewPane::headerStats() const {
    const auto& cat = homebrew::Catalog::instance();
    std::string stats = brls::getStr("app/homebrew/stats", std::to_string(packages_ ? packages_->size() : 0));
    const int updates = cat.updatesAvailable();
    if (updates > 0) stats += "  ·  " + brls::getStr("app/homebrew/stats_updates", std::to_string(updates));
    if (!query_.empty()) stats += "  ·  «" + query_ + "»";
    if (!updateAllStatus_.empty()) stats = updateAllStatus_;
    return style::headerMeta(
        stats, {style::buttonHint(brls::ControllerButton::BUTTON_LT, brls::ControllerButton::BUTTON_RT,
                                  "app/homebrew/hint_category"_i18n),
                style::buttonHint(brls::ControllerButton::BUTTON_BACK, "app/header_hint/refresh"_i18n)});
}

std::string HomebrewPane::searchHintLabel() const { return "app/homebrew/hint_search"_i18n; }
std::string HomebrewPane::secondaryHintLabel() const { return "app/homebrew/hint_sort"_i18n; }
std::string HomebrewPane::refreshHintLabel() const { return "app/homebrew/hint_refresh"_i18n; }
std::string HomebrewPane::startHintLabel() const {
    if (category_ == homebrew::Category::Sysmodules) return "app/homebrew/sysmodules_manage"_i18n;
    const int updates = homebrew::Catalog::instance().updatesAvailable();
    if (updates > 0 && !updatingAll_) return brls::getStr("app/homebrew/update_all", std::to_string(updates));
    return "";
}

int HomebrewPane::updatesAvailableCount() const {
    return homebrew::Catalog::instance().updatesAvailable();
}

void HomebrewPane::handleSearch() {
    auto alive = alive_;
    ui::openTextInput(
        [this, alive](std::string text) {
            if (!alive->load()) return;
            query_ = text;
            s_sessionQuery = text;
            rebuild(false);
        },
        "app/homebrew/hint_search"_i18n, "app/homebrew/search_hint"_i18n, 40, query_);
}

void HomebrewPane::handleSecondary() {
    sort_ = static_cast<homebrew::SortMode>((static_cast<size_t>(sort_) + 1) % static_cast<size_t>(homebrew::SortMode::Count));
    s_sessionSort = sort_;
    brls::Application::notify(brls::getStr("app/homebrew/sort_notify", brls::getStr(sortKey(sort_))));
    rebuild(false);
}

void HomebrewPane::handleRefresh() {
    brls::Application::notify("app/homebrew/refreshing"_i18n);
    loadCatalog(true);
}

void HomebrewPane::handleStart() {
    if (category_ == homebrew::Category::Sysmodules) {
        brls::Application::pushActivity(new SysmodulesView());
    } else if (homebrew::Catalog::instance().updatesAvailable() > 0 && !updatingAll_) {
        updateAll();
    }
}

void HomebrewPane::handleLT() {
    setCategory(static_cast<homebrew::Category>((static_cast<size_t>(category_) + homebrew::kCategoryCount - 1) %
                                                homebrew::kCategoryCount));
}

void HomebrewPane::handleRT() {
    setCategory(static_cast<homebrew::Category>((static_cast<size_t>(category_) + 1) % homebrew::kCategoryCount));
}

void HomebrewPane::loadCatalog(bool force) {
    auto& cat = homebrew::Catalog::instance();
    if (cat.loaded()) rebuild(false);
    if (loading_) return;
    loading_ = true;
    loadFailed_ = false;
    if (!cat.loaded()) showEmpty();
    auto alive = alive_;
    brls::async([this, alive, force]() {
        auto& c = homebrew::Catalog::instance();
        if (!c.loaded()) c.loadCached();
        if (alive->load()) brls::sync([this, alive]() {
            if (alive->load() && homebrew::Catalog::instance().loaded()) rebuild(false);
        });
        const homebrew::RefreshResult r = c.refresh(force);
        brls::sync([this, alive, r, force]() {
            if (!alive->load()) return;
            loading_ = false;
            loadFailed_ = !homebrew::Catalog::instance().loaded();
            if (force) {
                brls::Application::notify(
                    r.ok ? "app/homebrew/refreshed"_i18n
                         : (r.partial ? "app/homebrew/refreshed_partial"_i18n
                                      : "app/homebrew/refresh_failed"_i18n));
            }
            rebuild(true);
        });
    });
}

void HomebrewPane::rebuild(bool keepFocus) {
    const bool focusWasInRecycler = hubIsDescendantOf(brls::Application::getCurrentFocus(), recycler_);

    auto& cat = homebrew::Catalog::instance();
    seenGeneration_ = cat.generation();
    packages_ = cat.snapshot();
    installed_ = cat.installedSnapshot();
    items_ = homebrew::buildView(*packages_, *installed_, category_, sort_, query_, hb::today());
    counts_ = homebrew::countByCategory(*packages_, *installed_);
    sections_.clear();

    if (!items_.empty()) {
        const bool hasQuery = !catalog::search::preparedSearchQuery(query_).norm.spaced.empty();
        if (!hasQuery) {
            sections_.push_back({"", "", SectionHeaderStyle::Primary, items_});
        } else {
            std::vector<homebrew::ViewItem> exactItems;
            std::vector<homebrew::ViewItem> similarItems;
            for (const auto& it : items_) {
                if (it.is_similar) similarItems.push_back(it);
                else exactItems.push_back(it);
            }
            if (!exactItems.empty()) {
                sections_.push_back({"app/search/exact_matches"_i18n, "", SectionHeaderStyle::Primary, std::move(exactItems)});
            }
            if (!similarItems.empty()) {
                const bool noExact = sections_.empty();
                sections_.push_back({
                    "app/search/similar_matches"_i18n,
                    noExact ? "app/search/no_exact_matches"_i18n : "",
                    noExact ? SectionHeaderStyle::Warning : SectionHeaderStyle::Secondary,
                    std::move(similarItems)
                });
            }
        }
    }

    updateSidebarCounts();
    updateToolbar();
    notifyMetaChanged();

    if (items_.empty()) {
        if (focusWasInRecycler) returnFocusToSidebar();
        showEmpty();
        return;
    }

    emptyHolder_->setVisibility(brls::Visibility::GONE);
    recycler_->setVisibility(brls::Visibility::VISIBLE);

    int targetSec = 0;
    int targetIdx = 0;
    if (keepFocus && !focusedName_.empty()) {
        for (size_t s = 0; s < sections_.size(); ++s) {
            for (size_t i = 0; i < sections_[s].items.size(); ++i) {
                if (sections_[s].items[i].pkg->name == focusedName_) {
                    targetSec = static_cast<int>(s);
                    targetIdx = static_cast<int>(i);
                    break;
                }
            }
        }
    }
    HomebrewRowCell::s_lastFocusedColumn = targetIdx % HomebrewRowCell::kColumns;
    recycler_->setDefaultCellFocus(brls::IndexPath(targetSec, targetIdx / HomebrewRowCell::kColumns));
    recycler_->reloadData();
    recycler_->selectRowAt(brls::IndexPath(targetSec, targetIdx / HomebrewRowCell::kColumns), false);
    updateNavigationRoutes();

    if (focusWasInRecycler) {
        brls::Application::giveFocus(recycler_);
    }
}

void HomebrewPane::showEmpty() {
    recycler_->setVisibility(brls::Visibility::GONE);
    emptyHolder_->setVisibility(brls::Visibility::VISIBLE);
    auto& cat = homebrew::Catalog::instance();
    if (!cat.loaded()) {
        if (loadFailed_) {
            emptyState_->setContent(DashboardIcon::Kind::CloudError, "app/homebrew/error_title"_i18n,
                                    "app/homebrew/error_sub"_i18n, "app/homebrew/retry"_i18n, [this] { loadCatalog(true); });
        } else {
            emptyState_->setContent(DashboardIcon::Kind::Download, "app/homebrew/loading_title"_i18n,
                                    "app/homebrew/loading_sub"_i18n);
        }
    } else if (!query_.empty()) {
        emptyState_->setContent(DashboardIcon::Kind::Search, "app/homebrew/empty_title"_i18n, "app/homebrew/empty_sub"_i18n,
                                "app/homebrew/reset_search"_i18n, [this] {
                                    query_.clear();
                                    s_sessionQuery.clear();
                                    rebuild(false);
                                });
    } else if (category_ == homebrew::Category::Installed) {
        emptyState_->setContent(DashboardIcon::Kind::GameCards, "app/homebrew/installed_empty_title"_i18n,
                                "app/homebrew/installed_empty_sub"_i18n);
    } else {
        emptyState_->setContent(DashboardIcon::Kind::Search, "app/homebrew/empty_title"_i18n,
                                "app/homebrew/empty_cat_sub"_i18n);
    }
    updateNavigationRoutes();
}

void HomebrewPane::setCategory(homebrew::Category c) {
    if (c == category_) return;
    category_ = c;
    s_sessionCategory = c;
    hb::haptic(1);
    rebuild(false);
}

void HomebrewPane::updateAll() {
    if (updatingAll_) return;
    std::vector<homebrew::Package> todo;
    const auto& cat = homebrew::Catalog::instance();
    for (const auto& p : *packages_) {
        const homebrew::Installed in = cat.installed(p.name);
        if (in.present && !in.untracked && homebrew::statusFor(p, in) == homebrew::Status::UpdateAvailable)
            todo.push_back(p);
    }
    if (todo.empty()) return;

    auto* dialog = new brls::Dialog(brls::getStr("app/homebrew/update_all_confirm", std::to_string(todo.size())));
    auto alive = alive_;
    dialog->addButton("app/homebrew/btn_update"_i18n, [this, alive, todo]() {
        if (!alive->load()) return;
        updatingAll_ = true;
        updateToolbar();
        notifyMetaChanged();
        brls::async([this, alive, todo]() {
            int ok = 0;
            for (size_t i = 0; i < todo.size(); ++i) {
                const auto& p = todo[i];
                const std::string status = brls::getStr("app/homebrew/update_all_progress", std::to_string(i + 1),
                                                        std::to_string(todo.size()), p.title);
                brls::sync([this, alive, status]() {
                    if (!alive->load()) return;
                    updateAllStatus_ = status;
                    notifyMetaChanged();
                });
                const auto r = homebrew::Installer::instance().install(
                    p, homebrew::Catalog::instance().installed(p.name), nullptr, nullptr);
                if (r.ok) ++ok;
            }
            homebrew::Catalog::instance().rescanInstalled();
            const int total = static_cast<int>(todo.size());
            brls::sync([this, alive, ok, total]() {
                hb::packagesChanged();
                brls::Application::notify(brls::getStr("app/homebrew/update_all_done", std::to_string(ok),
                                                       std::to_string(total)));
                if (!alive->load()) return;
                updatingAll_ = false;
                updateAllStatus_.clear();
                rebuild(true);
            });
        });
    });
    dialog->setCancelable(true);
    dialog->open();
}

// ---------------------------------------------------------------------------
// Standalone HomebrewView wrapper (used by pctest/homebrew_ui)
// ---------------------------------------------------------------------------

HomebrewView::HomebrewView() = default;

void HomebrewView::onContentAvailable() {
    if (tabsBox) {
        tabsBox->clearViews();
        tabsBox->addView(new SectionTabBar(SectionTab::Homebrew));
    }

    HubHostCallbacks cb;
    cb.onMetaChanged = [this]() { syncChrome(); };
    cb.onHomebrewBadgeChanged = [this](int count) {
        if (tabsBox && !tabsBox->getChildren().empty()) {
            if (auto* bar = dynamic_cast<SectionTabBar*>(tabsBox->getChildren().front())) {
                bar->setHomebrewUpdatesCount(count);
            }
        }
    };

    pane_ = new HomebrewPane(cb);
    if (bodyHost) {
        bodyHost->clearViews();
        bodyHost->addView(pane_);
    }

    registerAction("", brls::ControllerButton::BUTTON_RB, [](brls::View*) {
        return true;
    }, true);
    registerAction("", brls::ControllerButton::BUTTON_LB, [](brls::View*) {
        hb::showPcSection();
        return true;
    }, true);
    registerAction("", brls::ControllerButton::BUTTON_RT, [this](brls::View*) {
        if (pane_) pane_->handleRT();
        return true;
    }, true);
    registerAction("", brls::ControllerButton::BUTTON_LT, [this](brls::View*) {
        if (pane_) pane_->handleLT();
        return true;
    }, true);

    registerAction("app/homebrew/hint_search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        if (pane_) pane_->handleSearch();
        return true;
    });
    registerAction("app/homebrew/hint_sort"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        if (pane_) pane_->handleSecondary();
        return true;
    });
    registerAction("app/homebrew/hint_refresh"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View*) {
        if (pane_) pane_->handleRefresh();
        return true;
    }, true);

    syncChrome();
    if (pane_ && pane_->defaultFocusView()) {
        brls::Application::giveFocus(pane_->defaultFocusView());
    }
}

void HomebrewView::syncChrome() {
    if (!pane_) return;
    if (statsHint) statsHint->setText(pane_->headerStats());
    const std::string startLbl = pane_->startHintLabel();
    if (!startLbl.empty()) {
        registerAction(startLbl, brls::ControllerButton::BUTTON_START, [this](brls::View*) {
            if (pane_) pane_->handleStart();
            return true;
        });
    } else {
        registerAction("", brls::ControllerButton::BUTTON_START, [](brls::View*) { return true; }, true);
    }
    brls::Application::getGlobalHintsUpdateEvent()->fire();
}

void HomebrewView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (resetState && pane_) pane_->onActivated();
}

void HomebrewView::onResume() {
    brls::Activity::onResume();
    if (pane_) pane_->onResumePane();
}

}  // namespace ui
