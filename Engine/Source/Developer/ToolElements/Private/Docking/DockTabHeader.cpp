#include "DockTabHeader.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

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
            (void)closeButton_->SetAccessibility("Close tab", {},
                                                 foreground_ ? AccessibleBehavior::Custom
                                                             : AccessibleBehavior::Excluded,
                                                 AccessibleBehavior::Excluded, false);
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

Result<void> DockTabHeader::AddCloseButton(Delegate<void()>&& onClose) noexcept {
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize({16, 16});
    auto result = icon.Value()->SetStyleBrush(
        StyleBrush::SvgForeground(VectorImageKey::FromPath("Common/Close"), {16, 16}));
    if (result) {
        result = button.Value()->Construct({.content = icon.Value(),
                                            .style = SimpleButtonStyle(),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .onClicked = Move(onClose),
                                            .focusable = foreground_});
    }

    if (result) {
        result = button.Value()->SetAccessibility("Close tab", {},
                                                  foreground_ ? AccessibleBehavior::Custom
                                                              : AccessibleBehavior::Excluded,
                                                  AccessibleBehavior::Excluded, false);
    }

    if (result) {
        result = TryAddChild(button.Value());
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
    if (closeButton_) {
        (void)closeButton_->SetRenderOpacity(foreground_ || IsHovered() ? 1.0f : 0.0f);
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
    const float closeWidth = closeButton_ ? 20.0f : 0.0f;
    return {content.x + closeWidth + padding.x + padding.z,
            math::Max(content.y, closeButton_ ? 18.0f : 0.0f) + padding.y + padding.w};
}

Result<void> DockTabHeader::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* child = ChildAt(0);
    if (!child || child->GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 내용은 여백 안에서 세로 가운데다(UE SDockTab 내용 슬롯 VAlign_Center).
    const Vec4 padding = Padding();
    const Vec2 inner{math::Max(0.0f, geometry.size.x - padding.x - padding.z),
                     math::Max(0.0f, geometry.size.y - padding.y - padding.w)};
    const float closeWidth = closeButton_ ? math::Min(20.0f, inner.x) : 0.0f;
    const float height = math::Min(inner.y, child->GetDesiredSize().y);
    const float top = padding.y + (inner.y - height) * 0.5f;
    auto result = child->ArrangeIfNeeded(GetGeometry().MakeChild(
        {math::Max(0.0f, inner.x - closeWidth), height}, {1, 0, 0, 1, padding.x, top}, {}, {}));
    if (result && closeButton_) {
        const float closeHeight = math::Min(inner.y, 18.0f);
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
