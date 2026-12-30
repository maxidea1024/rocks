#pragma once

#include "AnimationBlendDropSpot.h"

#include <Core/Delegate.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

// 격자 화면이 받은 끌기를 넘기는 처리기다(Docs/Design/AnimationBlend 10.5.5절). 요소의 OnDragOver,
// OnDrop, OnDragLeave와 뜻이 같다. leave는 놓은 뒤에도 온다.
struct AnimationBlendGridDropHandler {
    Delegate<ui::DragOverReply(const AnimationBlendDropSpot&, const ui::DragEvent&)> over{};
    Delegate<bool(const AnimationBlendDropSpot&, const ui::DragEvent&)> drop{};
    Delegate<void(const ui::DragEvent&)> leave{};
};

} // namespace rocks::editor
