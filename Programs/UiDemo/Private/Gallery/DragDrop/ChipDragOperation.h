#pragma once

#include "GalleryDragOperation.h"

// 색 칩을 끄는 연산이다(Docs/Design/UiToolkit 29.6절). 이동으로 놓이면 칩을 접는다(Reset이
// 되돌린다).
namespace rocks::ui::gallery {

class ChipDragOperation final : public GalleryDragOperation {
    ROCKS_UI_DRAG_OPERATION(ChipDragOperation, GalleryDragOperation)

public:
    ChipDragOperation(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      WeakPtr<Element> chip) noexcept
        : GalleryDragOperation(allocator, Move(shaper)), chip_(Move(chip)) {
    }

    void RemoveFromSource() noexcept override {
        if (auto chip = chip_.Lock()) {
            chip->SetVisibility(Visibility::Collapsed);
        }
    }

private:
    WeakPtr<Element> chip_;
};

} // namespace rocks::ui::gallery
