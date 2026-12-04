#include <UiFramework/DragDrop/DropHintPaint.h>

#include <UiCore/PaintList.h>

namespace rocks::ui {

Result<void> PaintDropHint(PaintList& list, int32 layer, const Geometry& geometry,
                           DropHintState state, const DropTargetStyle& style) noexcept {
    const StyleBrush* brush = nullptr;
    switch (state) {
    case DropHintState::None:
        return Result<void>::Success();
    case DropHintState::Candidate:
        brush = &style.candidate;
        break;
    case DropHintState::Rejected:
        brush = &style.rejected;
        break;
    case DropHintState::Active:
        brush = &style.active;
        break;
    }

    return list.TryAddBrush(geometry, brush->Resolve(list.Theme(), list.ColorContext()),
                            LinearColor(1, 1, 1, 1), layer);
}

} // namespace rocks::ui
