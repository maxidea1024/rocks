#pragma once

#include "DragDropStatus.h"

#include <UiFramework/Text/TextShaper.h>

// 끌 수 있는 색 칩이다(Docs/Design/UiToolkit 29.6절): 누르고 문턱(5 px) 전에 놓으면 클릭, 넘으면
// ChipDragOperation으로 끌기를 시작한다(누름 reply의 detectDrag).
namespace rocks::ui::gallery {

class DragChip final : public Element {
    ROCKS_UI_ELEMENT(DragChip, Element)

public:
    DragChip(GalleryContext& context, SharedPtr<TextShaper> shaper,
             SharedPtr<DragDropStatus> status) noexcept;

    Result<void> Initialize(StringView name, ThemeSlot color) noexcept;
    StringView Name() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    PointerReply OnDragDetected(const PointerEvent& event) noexcept override;

private:
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<DragDropStatus> status_;
    String name_;
    bool pressed_ = false;
};

} // namespace rocks::ui::gallery
