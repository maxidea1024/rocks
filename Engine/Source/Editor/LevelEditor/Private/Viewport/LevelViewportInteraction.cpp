#include "LevelViewportInteraction.h"

#include <Core/Move.h>

namespace rocks::editor {

void LevelViewportInteraction::SetOnClick(ClickHandler&& handler) noexcept {
    onClick_ = Move(handler);
}

void LevelViewportInteraction::SetOnMarquee(MarqueeHandler&& handler) noexcept {
    onMarquee_ = Move(handler);
}

bool LevelViewportInteraction::OnLeftDown(const EditorViewportPointer& pointer) noexcept {
    return gizmo_.OnLeftDown(pointer);
}

void LevelViewportInteraction::OnLeftDrag(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnLeftDrag(pointer);
}

void LevelViewportInteraction::OnLeftUp(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnLeftUp(pointer);
}

void LevelViewportInteraction::OnLeftLost() noexcept {
    gizmo_.OnLeftLost();
}

void LevelViewportInteraction::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    gizmo_.OnHover(pointer);
}

void LevelViewportInteraction::OnClick(const EditorViewportClick& click) noexcept {
    onClick_.ExecuteIfBound(click);
}

void LevelViewportInteraction::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    onMarquee_.ExecuteIfBound(marquee);
}

} // namespace rocks::editor
