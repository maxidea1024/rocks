#include "DockTabHeader.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

#include "CurrentTabIndicator.h"
#include "DockSidebarButton.h"
#include "DockTabLooks.h"

namespace rocks::ui {

namespace {

// 뒤에 있는 탭의 색 있는 아이콘 불투명도다(UE SDockTab::GetIconColor).
constexpr float DimmedIconOpacity = 0.7f;
constexpr LogCategory LogDockTab{"ToolElements.DockTab"};
// 깜빡임 시간과 횟수다(UE SDockTabDefs — SDockTab.cpp 21·24행: 1초, 초당 두 번).
constexpr double DockTabFlashSeconds = 1.0;
constexpr float DockTabFlashCount = 2.0f;
// 끌면서 탭 위에 머물러야 하는 시간이다(UE SDockTabDefs::DragTimerActivate).
constexpr double DockTabDragActivateSeconds = 0.75;
// 닫기 버튼이다(Docs/Design/UiToolkit 6.1절 — UE SDockTab 743–757행 CloseButton, 아이콘
// StarshipCoreStyle 1866–1869행 close-small Icon16x16). 칸은 아이콘에 UE ContentPadding
// (0, 1.5, 0, 0)을 더한 크기다.
constexpr Vec2 CloseIconSize{16.0f, 16.0f};
constexpr float CloseSlotWidth = 16.0f;
constexpr float CloseSlotHeight = 17.5f;
// 탭 아이콘 크기와, 아이콘 칸(둘레 여백 포함)에서 이름까지의 간격이다(UE Icon16x16, 칸 여백
// (0, 0, 5, 0)).
constexpr Vec2 TabIconSize{16.0f, 16.0f};
constexpr float TabIconGap = 5.0f;
// 이름 위아래 여백이다(UE 이름 칸 두 겹의 Padding (0, 1)).
constexpr float TabNamePadding = 2.0f;
// 이름을 숨긴 탭의 폭이다(UE FDockingConstants::MaxTabSizeNoNameCantCloseWidth·
// MaxTabSizeNoNameWidth).
constexpr float NamelessTabWidth = 32.0f;
constexpr float NamelessClosableTabWidth = 53.0f;
constexpr TextLiteral CloseTabText = Loc("ToolElements.DockTab.Close", "Close Tab");

// 앱 전체에서 지금 쓰는 탭이다(UE FGlobalTabmanager::ActiveTabPtr). 머리가 사라지면 비운다. UI
// 스레드만 읽고 쓴다.
DockTabHeader* currentTab = nullptr;

void SetCloseAccessibility(Button& button, bool foreground) noexcept {
    // 앞에 보이는 탭의 닫기만 접근 트리에 둔다(뒤 탭 버튼은 보이지 않아 초점·읽기에서 뺀다).
    if (auto set = button.SetAccessibility(CloseTabText, {},
                                           foreground ? AccessibleBehavior::Custom
                                                      : AccessibleBehavior::Excluded,
                                           AccessibleBehavior::Excluded, false);
        !set) {
        Log::Warning(LogDockTab, "The close tab accessibility could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace

DockTabHeader::DockTabHeader(Allocator& allocator, DockTabLook look,
                             const DockTabStyle& style) noexcept
    : Element(allocator), allocator_(allocator), look_(look), style_(style) {
    SetClipToBounds(true);
}

DockTabHeader::~DockTabHeader() noexcept {
    if (currentTab == this) {
        currentTab = nullptr;
    }
}

void DockTabHeader::MakeCurrent() noexcept {
    if (look_ == DockTabLook::Major || currentTab == this) {
        return;
    }

    DockTabHeader* previous = currentTab;
    currentTab = this;
    if (previous != nullptr) {
        previous->RefreshCurrent();
    }

    RefreshCurrent();
}

void DockTabHeader::ClearCurrent() noexcept {
    DockTabHeader* previous = currentTab;
    currentTab = nullptr;
    if (previous != nullptr) {
        previous->RefreshCurrent();
    }
}

bool DockTabHeader::IsCurrent() const noexcept {
    return currentTab == this;
}

void DockTabHeader::SetSidebarButton(DockSidebarButton* button) noexcept {
    sidebarButton_ = button;
    RefreshCurrent();
}

void DockTabHeader::RefreshCurrent() noexcept {
    InvalidatePaint();
    if (sidebarButton_ != nullptr) {
        sidebarButton_->SetCurrent(IsCurrent());
    }
}

void DockTabHeader::SetLook(DockTabLook look, const DockTabStyle& style) noexcept {
    look_ = look;
    if (look_ == DockTabLook::Major && IsCurrent()) {
        ClearCurrent();
    }

    if (style_ == style) {
        return;
    }

    style_ = style;
    InvalidateLayout();
    InvalidatePaint();
}

void DockTabHeader::SetForeground(bool foreground) noexcept {
    if (foreground_ != foreground) {
        foreground_ = foreground;
        UpdateIconOpacity();
        if (closeButton_) {
            if (!foreground_) {
                Application* app = Application::Find(*this);
                if (app) {
                    app->ReleaseInputForSubtree(*closeButton_);
                }
            }

            closeButton_->SetFocusable(foreground_);
            SetCloseAccessibility(*closeButton_, foreground_);
        }

        UpdateCloseButtonVisibility();
        InvalidatePaint();
    }
}

bool DockTabHeader::IsForeground() const noexcept {
    return foreground_;
}

bool DockTabHeader::IsHovered() const noexcept {
    return hoverCount_ != 0;
}

Result<void> DockTabHeader::AddCloseButton(Delegate<void()>&& onClose,
                                           const SharedPtr<TextShaper>& shaper) noexcept {
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    icon.Value()->SetDesiredSize(CloseIconSize);
    // 아이콘은 누름을 가로채지 않는다(누름은 버튼이 받는다).
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto result =
        icon.Value()->SetStyleBrush(StyleBrush::SvgForeground(icons::CloseSmall, CloseIconSize));
    if (result) {
        result = button.Value()->Construct({.content = icon.Value(),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .onClicked = Move(onClose),
                                            .focusable = foreground_});
    }

    if (result) {
        result = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (result) {
        result = TryAddChild(button.Value());
    }

    if (result) {
        SetCloseAccessibility(*button.Value(), foreground_);
    }

    // 툴팁 "Close Tab"이다(글자 셰이퍼가 있는 도킹 영역만 — DockManager::SetTextShaper).
    if (result && shaper) {
        result = SetTextToolTip(*button.Value(), allocator_, shaper, CloseTabText);
    }

    if (result) {
        closeButton_ = button.Value();
        UpdateCloseButtonVisibility();
    }

    return result;
}

StyleBrush DockTabHeader::IconBrush() const noexcept {
    StyleBrush brush = StyleBrush::SvgForeground(iconKey_, TabIconSize);
    if (iconColor_) {
        brush.fill = ColorRef::Specified(*iconColor_);
    }

    return brush;
}

Result<void> DockTabHeader::SetIconColor(Optional<LinearColor> color) noexcept {
    iconColor_ = color;
    if (!icon_) {
        return Result<void>::Success();
    }

    UpdateIconOpacity();
    return icon_->SetStyleBrush(IconBrush());
}

void DockTabHeader::UpdateIconOpacity() noexcept {
    if (!icon_) {
        return;
    }

    const bool dimmed = iconColor_ && !foreground_ && !IsHovered();
    if (auto set = icon_->SetRenderOpacity(dimmed ? DimmedIconOpacity : 1.0f); !set) {
        Log::Warning(LogDockTab, "The tab icon opacity could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

Result<void> DockTabHeader::SetIcon(VectorImageKey icon) noexcept {
    iconKey_ = icon;
    if (icon.IsNull()) {
        if (icon_) {
            (void)RemoveChild(*icon_);
            icon_.Reset();
            InvalidateLayout();
        }

        return Result<void>::Success();
    }

    const StyleBrush brush = IconBrush();
    if (icon_) {
        return icon_->SetStyleBrush(brush);
    }

    auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->SetDesiredSize(TabIconSize);
    made.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto result = made.Value()->SetStyleBrush(brush);
    if (result) {
        result = TryAddChild(made.Value());
    }

    if (result) {
        icon_ = made.Value();
        UpdateIconOpacity();
    }

    return result;
}

Result<void> DockTabHeader::SetNameHidden(bool hidden, const Text& name) noexcept {
    if (nameHidden_ == hidden) {
        return Result<void>::Success();
    }

    // 숨기면 글자가 없으므로 머리가 스스로 이름을 준다. 보이면 이름 레이블이 준다.
    const Text shown = hidden ? name.Clone() : Text();
    auto set =
        SetAccessibility(shown, {}, hidden ? AccessibleBehavior::Custom : AccessibleBehavior::Auto,
                         AccessibleBehavior::Auto, true);
    if (!set) {
        return set;
    }

    nameHidden_ = hidden;
    if (Element* title = ChildAt(0); title != nullptr) {
        title->SetVisibility(hidden ? Visibility::Collapsed : Visibility::Visible);
    }

    InvalidateLayout();
    return Result<void>::Success();
}

Element* DockTabHeader::ShownName() const noexcept {
    Element* child = ChildAt(0);
    return child != nullptr && child->GetVisibility() != Visibility::Collapsed ? child : nullptr;
}

bool DockTabHeader::IsCloseButtonAt(Vec2 windowPoint) const noexcept {
    return closeButton_ && (foreground_ || IsHovered()) &&
           closeButton_->GetGeometry().Contains(windowPoint);
}

void DockTabHeader::UpdateCloseButtonVisibility() noexcept {
    UpdateIconOpacity();
    if (!closeButton_) {
        return;
    }

    // 숨김은 불투명도 0이다(UE는 Hidden — Rocks는 hit를 남겨 첫 이동의 누름을 놓치지
    // 않는다, 6.1절).
    if (auto set = closeButton_->SetRenderOpacity(foreground_ || IsHovered() ? 1.0f : 0.0f); !set) {
        Log::Warning(LogDockTab, "The close tab button visibility could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void DockTabHeader::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        UpdateCloseButtonVisibility();
        InvalidatePaint();
    }
}

void DockTabHeader::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ && --hoverCount_ == 0) {
        UpdateCloseButtonVisibility();
        InvalidatePaint();
    }
}

void DockTabHeader::SetOnDragActivate(Delegate<void()>&& activate) noexcept {
    onDragActivate_ = Move(activate);
}

void DockTabHeader::OnDragEnter(const DragEvent&) noexcept {
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (dragTimer_ || foreground_ || !onDragActivate_.IsBound() || !app || !self) {
        return;
    }

    auto timer = app->StartTimer(self, DockTabDragActivateSeconds,
                                 Delegate<void()>::CreateLambda([this]() noexcept {
                                     // 한 번만 부른다. 콜백 안에서 자기 타이머를 놓아도 된다.
                                     dragTimer_.Reset();
                                     onDragActivate_.ExecuteIfBound();
                                 }));
    if (!timer) {
        Log::Warning(LogDockTab, "The tab drag timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    dragTimer_ = Move(timer.Value());
}

void DockTabHeader::OnDragLeave(const DragEvent&) noexcept {
    dragTimer_.Reset();
}

Vec4 DockTabHeader::Padding() const noexcept {
    const Vec4 padding = style_.tabPadding;
    return {padding.x, padding.y * style_.verticalPaddingScale, padding.z,
            padding.w * style_.verticalPaddingScale};
}

Vec2 DockTabHeader::ComputeDesiredSize(float) const noexcept {
    const Element* name = ShownName();
    const Vec2 content = name ? name->GetDesiredSize() + Vec2{0.0f, TabNamePadding * 2.0f} : Vec2{};
    const Vec4 padding = Padding();
    const float closeWidth = closeButton_ ? CloseSlotWidth : 0.0f;
    const Vec2 iconSlot = TabIconSize + Vec2{2.0f, 2.0f} * style_.iconBorderPadding;
    const float iconWidth = icon_ ? iconSlot.x + TabIconGap : 0.0f;
    const float height = math::Max(
        content.y, math::Max(closeButton_ ? CloseSlotHeight : 0.0f, icon_ ? iconSlot.y : 0.0f));
    const float width = nameHidden_ ? (closeButton_ ? NamelessClosableTabWidth : NamelessTabWidth)
                                    : iconWidth + content.x + closeWidth + padding.x + padding.z;
    return {width, height + padding.y + padding.w};
}

Result<void> DockTabHeader::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 내용은 여백 안에서 세로 가운데다(UE SDockTab 내용 슬롯 VAlign_Center). 내용이 접혀도 닫기
    // 버튼은 놓는다(원하는 크기가 닫기 칸을 포함한다).
    const Vec4 padding = Padding();
    const Vec2 inner{math::Max(0.0f, geometry.size.x - padding.x - padding.z),
                     math::Max(0.0f, geometry.size.y - padding.y - padding.w)};
    const float closeWidth = closeButton_ ? math::Min(CloseSlotWidth, inner.x) : 0.0f;
    // 아이콘은 이름보다 먼저 자리를 받는다. 좁아지면 이름이 줄고, 더 좁아지면 아이콘이 잘린다.
    // 이름을 숨기면 아이콘 뒤 간격이 없다.
    const float border = style_.iconBorderPadding;
    const float iconSlot =
        icon_ ? TabIconSize.x + border * 2.0f + (nameHidden_ ? 0.0f : TabIconGap) : 0.0f;
    const float iconWidth = math::Min(iconSlot, math::Max(0.0f, inner.x - closeWidth));
    Element* child = ShownName();
    auto result = Result<void>::Success();
    if (icon_) {
        result = icon_->ArrangeIfNeeded(GetGeometry().MakeChild(
            TabIconSize,
            {1, 0, 0, 1, padding.x + border, padding.y + (inner.y - TabIconSize.y) * 0.5f}, {},
            {}));
    }

    if (result && child) {
        const float height = math::Min(inner.y, child->GetDesiredSize().y);
        const float top = padding.y + (inner.y - height) * 0.5f;
        result = child->ArrangeIfNeeded(
            GetGeometry().MakeChild({math::Max(0.0f, inner.x - closeWidth - iconWidth), height},
                                    {1, 0, 0, 1, padding.x + iconWidth, top}, {}, {}));
    }

    if (result && closeButton_) {
        const float closeHeight = math::Min(inner.y, CloseSlotHeight);
        // 이름을 숨긴 메이저 탭은 아이콘 칸과 닫기 칸이 안쪽 폭을 넘는다. 닫기가 뒤로 밀린다.
        const float closeLeft =
            nameHidden_ ? math::Max(iconSlot, inner.x - closeWidth) : inner.x - closeWidth;
        result = closeButton_->ArrangeIfNeeded(GetGeometry().MakeChild(
            {closeWidth, closeHeight},
            {1, 0, 0, 1, padding.x + closeLeft, padding.y + (inner.y - closeHeight) * 0.5f}, {},
            {}));
    }

    return result;
}

void DockTabHeader::Flash() noexcept {
    flashTimer_.Reset();
    flashSeconds_ = 0.0;
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double delta) noexcept {
            flashSeconds_ += delta > 0 ? delta : 0;
            if (flashSeconds_ >= DockTabFlashSeconds) {
                flashTimer_.Reset();
            }

            InvalidatePaint();
        }));
    if (!timer) {
        Log::Warning(LogDockTab, "The tab flash timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    flashTimer_ = Move(timer.Value());
    InvalidatePaint();
}

float DockTabHeader::FlashOpacity() const noexcept {
    if (!flashTimer_) {
        return 0.0f;
    }

    // UE SDockTab::GetFlashValue다: 사인파를 0..1로 옮기고 남은 시간만큼 줄인다.
    const auto progress = static_cast<float>(flashSeconds_ / DockTabFlashSeconds);
    const float wave =
        0.5f * (math::Sin(progress * 2.0f * math::Pi<float> * DockTabFlashCount) + 1.0f);
    return wave * (1.0f - progress);
}

Result<void> DockTabHeader::OnPaint(PaintList& list, int32 layer) const noexcept {
    // UE SDockTab::GetImageBrush: 앞 탭 → ForegroundBrush, 올림 → HoveredBrush, 그 밖 →
    // NormalBrush.
    const StyleBrush& brush = foreground_   ? style_.foreground
                              : IsHovered() ? style_.hovered
                                            : style_.normal;
    if (brush.mode != BrushMode::None) {
        auto painted = list.TryAddBrush(
            GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()), {1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    // 지금 쓰는 탭은 맨 위 1픽셀에 가운데가 밝은 줄이 있다(UE ActiveTabIndicator).
    if (IsCurrent() && look_ != DockTabLook::Major) {
        const LinearColor color =
            style_.currentIndicator.Resolve(list.Theme(), list.ColorContext());
        auto painted =
            PaintCurrentTabIndicator(list, GetGeometry(), color, CurrentIndicatorEdge::Top, layer);
        if (!painted) {
            return painted;
        }
    }

    // 깜빡임은 바탕과 표시 줄 위, 글자 아래다(UE SDockTab의 겹침 순서).
    const float flash = FlashOpacity();
    if (flash <= 0.0f || style_.flash.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), style_.flash.Resolve(list.Theme(), list.ColorContext()),
                            {1, 1, 1, flash}, layer);
}

void DockTabHeader::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const DockTabStyle& next = FindStyleOfLook(host, look_);
    if (style_ == next) {
        return;
    }

    style_ = next;
    InvalidateLayout();
    InvalidatePaint();
}

ColorRef DockTabHeader::PaintForegroundColor(bool) const noexcept {
    // 사용자가 정한 전경색이 있으면 그것이다(UE SDockTab ForegroundColor 인자).
    const ColorRef assigned = GetForegroundColor();
    if (assigned.source != ColorSource::Foreground) {
        return assigned;
    }

    // UE SDockTab::GetForegroundColor의 순서다.
    return IsCurrent()   ? style_.activeForeground
           : IsHovered() ? style_.hoveredForeground
           : foreground_ ? style_.foregroundForeground
                         : style_.normalForeground;
}

} // namespace rocks::ui
