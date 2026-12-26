#include "LevelViewportInteraction.h"

#include <Core/Move.h>

namespace rocks::editor {

void LevelViewportInteraction::SetOnClick(ClickHandler&& handler) noexcept {
    onClick_ = Move(handler);
}

void LevelViewportInteraction::SetOnMarquee(MarqueeHandler&& handler) noexcept {
    onMarquee_ = Move(handler);
}

bool LevelViewportInteraction::OnPress(const EditorViewportPointer& pointer) noexcept {
    return gizmo_.OnPress(pointer);
}

void LevelViewportInteraction::OnDrag(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnDrag(pointer);
}

void LevelViewportInteraction::OnRelease(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnRelease(pointer);
}

void LevelViewportInteraction::OnPressLost() noexcept {
    gizmo_.OnPressLost();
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
