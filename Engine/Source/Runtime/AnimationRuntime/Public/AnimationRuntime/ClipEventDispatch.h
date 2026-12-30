#pragma once

#include <AnimationRuntime/DispatchedClipEvent.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 한 프레임의 이벤트 처리 목록이다(Docs/Design/AnimationRuntime 8.3절, UE
// UAnimInstance::TriggerAnimNotifies). 부르는 쪽은 triggered(일반 이벤트) → ended → began → ticked
// 순서로 처리기를 부른다(UE와 같은 순서).
struct ClipEventDispatch {
    explicit ClipEventDispatch(Allocator& allocator) noexcept
        : triggered(allocator), began(allocator), ended(allocator), ticked(allocator) {
    }

    void Clear() noexcept {
        triggered.Clear();
        began.Clear();
        ended.Clear();
        ticked.Clear();
    }

    Array<DispatchedClipEvent> triggered;
    Array<DispatchedClipEvent> began;
    Array<DispatchedClipEvent> ended;
    Array<DispatchedClipEvent> ticked;
};

} // namespace rocks
