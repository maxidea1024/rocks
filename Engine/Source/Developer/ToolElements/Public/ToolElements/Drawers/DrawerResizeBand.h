#pragma once

#include <UiCore/Element.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 서랍 몸체 바깥 가장자리에 붙는 크기 조절 띠다(UE SDrawerOverlay·STabDrawer의 resize handle).
// 올리거나 끄는 동안만 강조 brush를 그리고, 누름과 커서는 부모 DrawerOverlay가 처리한다.
//
// 사용 예(DrawerOverlay가 만든다):
//   auto band = SharedPtr<DrawerResizeBand>::TryMake(allocator, allocator, style.handleHighlight);
//   band.Value()->SetResizing(true);
//
// 수명: UI 스레드 전용이다.
class ROCKS_TOOLELEMENTS_API DrawerResizeBand final : public Element {
    ROCKS_UI_ELEMENT(DrawerResizeBand, Element)

public:
    DrawerResizeBand(Allocator& allocator, const StyleBrush& highlight) noexcept;

    // 끄는 동안 참이다(포인터가 띠를 벗어나도 강조가 남는다).
    void SetResizing(bool resizing) noexcept;
    bool IsHighlighted() const noexcept;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    StyleBrush highlight_;
    bool hovered_ = false;
    bool resizing_ = false;
};

} // namespace rocks::ui
