#pragma once

#include <Core/Delegate.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

// 타임라인의 트랙이 받은 끌기를 넘기는 처리기다(Docs/Design/AnimationComposition 13.14.7절). 요소의
// OnDragOver, OnDrop, OnDragLeave와 뜻이 같다. leave는 놓은 뒤에도 온다.
struct AnimationTimelineDropHandler {
    Delegate<ui::DragOverReply(const ui::DragEvent&)> over{};
    Delegate<bool(const ui::DragEvent&)> drop{};
    Delegate<void(const ui::DragEvent&)> leave{};
};

} // namespace rocks::editor
