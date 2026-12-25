#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 층이 이번 배치에서 그릴 요소 next를 visible과 맞바꾼다. 같은 요소를 같은 순서로 담고 있으면
// 그대로 두고 거짓이다(그리기 계획을 버리지 않게).
inline bool TakeVisibleElements(Array<SharedPtr<ui::Element>>& visible,
                                Array<SharedPtr<ui::Element>>& next) noexcept {
    bool same = visible.Size() == next.Size();
    for (usize index = 0; same && index < visible.Size(); ++index) {
        same = visible[index].Get() == next[index].Get();
    }

    if (same) {
        return false;
    }

    Array<SharedPtr<ui::Element>> previous = static_cast<Array<SharedPtr<ui::Element>>&&>(visible);
    visible = static_cast<Array<SharedPtr<ui::Element>>&&>(next);
    next = static_cast<Array<SharedPtr<ui::Element>>&&>(previous);
    return true;
}

} // namespace rocks::editor
