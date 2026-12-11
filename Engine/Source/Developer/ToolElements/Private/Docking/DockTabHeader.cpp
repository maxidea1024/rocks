#include "DockTabHeader.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogDockTab{"ToolElements.DockTab"};
// 닫기 버튼이다(Docs/Design/UiToolkit 6.1절 — UE SDockTab 743–757행 CloseButton, 아이콘
// StarshipCoreStyle 1866–1869행 close-small Icon16x16). 칸은 아이콘 + 여백(UE ContentPadding
// (0, 1.5, 0, 0)을 세로 가운데로 둔 크기)이다.
constexpr Vec2 CloseIconSize{16.0f, 16.0f};
constexpr float CloseSlotWidth = 20.0f;
constexpr float CloseSlotHeight = 18.0f;
constexpr TextLiteral CloseTabText = Loc("ToolElements.DockTab.Close", "Close Tab");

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

DockTabHeader::DockTabHeader(Allocator& allocator, const DockTabStyle& style) noexcept
    : Element(allocator), allocator_(allocator), style_(style) {
    SetClipToBounds(true);
}

void DockTabHeader::SetForeground(bool foreground) noexcept {
    if (foreground_ != foreground) {
        foreground_ = foreground;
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

bool DockTabHeader::IsCloseButtonAt(Vec2 windowPoint) const noexcept {
    return closeButton_ && (foreground_ || IsHovered()) &&
           closeButton_->GetGeometry().Contains(windowPoint);
}

void DockTabHeader::UpdateCloseButtonVisibility() noexcept {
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

Vec4 DockTabHeader::Padding() const noexcept {
    const Vec4 padding = style_.tabPadding;
    return {padding.x, padding.y * style_.verticalPaddingScale, padding.z,
            padding.w * style_.verticalPaddingScale};
}

Vec2 DockTabHeader::ComputeDesiredSize(float) const noexcept {
    const Element* child = ChildAt(0);
    const Vec2 content =
        child && child->GetVisibility() != Visibility::Collapsed ? child->GetDesiredSize() : Vec2{};
    const Vec4 padding = Padding();
    const float closeWidth = closeButton_ ? CloseSlotWidth : 0.0f;
    return {content.x + closeWidth + padding.x + padding.z,
            math::Max(content.y, closeButton_ ? CloseSlotHeight : 0.0f) + padding.y + padding.w};
}

Result<void> DockTabHeader::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 내용은 여백 안에서 세로 가운데다(UE SDockTab 내용 슬롯 VAlign_Center). 내용이 접혀도 닫기
    // 버튼은 놓는다(원하는 크기가 닫기 칸을 포함한다).
    const Vec4 padding = Padding();
    const Vec2 inner{math::Max(0.0f, geometry.size.x - padding.x - padding.z),
                     math::Max(0.0f, geometry.size.y - padding.y - padding.w)};
    const float closeWidth = closeButton_ ? math::Min(CloseSlotWidth, inner.x) : 0.0f;
    Element* child = ChildAt(0);
    auto result = Result<void>::Success();
    if (child && child->GetVisibility() != Visibility::Collapsed) {
        const float height = math::Min(inner.y, child->GetDesiredSize().y);
        const float top = padding.y + (inner.y - height) * 0.5f;
        result = child->ArrangeIfNeeded(GetGeometry().MakeChild(
            {math::Max(0.0f, inner.x - closeWidth), height}, {1, 0, 0, 1, padding.x, top}, {}, {}));
    }

    if (result && closeButton_) {
        const float closeHeight = math::Min(inner.y, CloseSlotHeight);
        result = closeButton_->ArrangeIfNeeded(
            GetGeometry().MakeChild({closeWidth, closeHeight},
                                    {1, 0, 0, 1, padding.x + inner.x - closeWidth,
                                     padding.y + (inner.y - closeHeight) * 0.5f},
                                    {}, {}));
    }

    return result;
}

Result<void> DockTabHeader::OnPaint(PaintList& list, int32 layer) const noexcept {
    // UE SDockTab::GetImageBrush: 앞 탭 → ForegroundBrush, 올림 → HoveredBrush, 그 밖 →
    // NormalBrush.
    const StyleBrush& brush = foreground_   ? style_.foreground
                              : IsHovered() ? style_.hovered
                                            : style_.normal;
    if (brush.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            {1, 1, 1, 1}, layer);
}

void DockTabHeader::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const DockTabStyle* style = host.FindStyle<DockTabStyle>(DockTabStyleName);
    const DockTabStyle& next = style ? *style : DefaultDockTabStyle();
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

    // UE SDockTab::GetForegroundColor(비활성 창의 탭 기준): 앞 탭 ForegroundForeground, 올림
    // HoveredForeground, 그 밖 NormalForeground. 키보드 초점이 있는 탭(activeForeground)은 초점
    // 경로가 생기면 더한다.
    return foreground_   ? style_.foregroundForeground
           : IsHovered() ? style_.hoveredForeground
                         : style_.normalForeground;
}

} // namespace rocks::ui
