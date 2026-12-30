#pragma once

#include "GalleryDragOperation.h"

// 순서 바꾸기 목록의 행을 끄는 연산이다(Docs/Design/UiToolkit 29.6절). 같은 목록에 놓으면 순서를
// 바꾸고, 다른 놓을 곳(Anything)에 이동으로 놓으면 목록에서 뺀다.
namespace rocks::ui::gallery {

class ReorderList;

class RowDragOperation final : public GalleryDragOperation {
    ROCKS_UI_DRAG_OPERATION(RowDragOperation, GalleryDragOperation)

public:
    RowDragOperation(Allocator& allocator, SharedPtr<TextShaper> shaper, WeakPtr<Element> list,
                     usize row) noexcept;

    // 원천 목록이다(사라졌으면 null).
    ReorderList* List() const noexcept;
    usize Row() const noexcept;
    void RemoveFromSource() noexcept override;

private:
    WeakPtr<Element> list_;
    usize row_;
};

} // namespace rocks::ui::gallery
