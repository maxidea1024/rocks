#include <Core/Math/MathUtility.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuWidgetSlot.h>

namespace rocks::ui {

MenuWidgetSlot::MenuWidgetSlot(Allocator& allocator, MenuPanel* panel) noexcept
    : Frame(allocator), panel_(panel) {
    // 여백용 틀이라 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다). None은 실패하지 않는다.
    (void)SetStyleBrush(StyleBrush::None());
}

void MenuWidgetSlot::SetIcon(VectorImageKey icon, float left, float size) noexcept {
    icon_ = icon;
    iconLeft_ = left;
    iconSize_ = size;
    InvalidatePaint();
}

Result<void> MenuWidgetSlot::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (auto painted = Frame::OnPaint(list, layer); !painted || icon_ == VectorImageKey{}) {
        return painted;
    }

    const Vec2 size{iconSize_, iconSize_};
    const float top = math::Round((GetGeometry().size.y - iconSize_) * 0.5f);
    const LinearColor ink =
        ColorRef{ColorSource::SubduedForeground}.Resolve(list.Theme(), list.ColorContext());
    return list.TryAddBrush(GetGeometry().MakeChild(size, {1, 0, 0, 1, iconLeft_, top}, {}, {}),
                            Brush::Vector(icon_, size), ink, layer);
}

void MenuWidgetSlot::OnMouseEnter(uint32 user) noexcept {
    Frame::OnMouseEnter(user);
    if (panel_ && IsEnabled()) {
        panel_->OnWidgetHovered();
    }
}

void MenuWidgetSlot::OnMouseLeave(uint32 user) noexcept {
    Frame::OnMouseLeave(user);
    if (panel_) {
        panel_->OnWidgetUnhovered();
    }
}

PointerReply MenuWidgetSlot::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    // 위젯을 누르면 그 위젯을 쓰려는 것이다 — 기다리지 않고 하위 메뉴를 닫는다. 누름은 위젯이
    // 받는다.
    if (panel_ && IsEnabled()) {
        panel_->SwitchSubMenu(nullptr);
    }

    return Frame::OnPreviewPointerDown(event);
}

} // namespace rocks::ui
