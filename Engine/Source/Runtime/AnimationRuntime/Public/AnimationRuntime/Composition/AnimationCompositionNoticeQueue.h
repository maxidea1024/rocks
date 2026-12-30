#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionNotice.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::animation_composition_detail {

// 재생기가 아직 내지 않은 통지다(Docs/Design/AnimationComposition 6.8절). 살아 있는 재생마다 Ended
// 한 자리를 늘 잡아 두므로 Ended를 넣는 일은 실패하지 않는다.
class AnimationCompositionNoticeQueue {
public:
    explicit AnimationCompositionNoticeQueue(Allocator& allocator) noexcept : notices_(allocator) {
    }

    // 통지 count개를 더 넣을 자리를 잡는다. 성공하면 다음 Push count번은 실패하지 않는다.
    Result<void> Reserve(usize count) noexcept;

    // 새 재생의 Ended 자리를 잡는다. 앞서 Reserve로 한 자리를 더 잡아 두었어야 한다.
    void HoldEnded() noexcept;

    // Ended가 아닌 통지를 넣는다.
    Result<void> Push(const AnimationCompositionNotice& notice) noexcept;
    // 잡아 둔 자리에 Ended를 넣는다.
    void PushEnded(const AnimationCompositionNotice& notice) noexcept;

    // 종류의 순서로, 같은 종류면 넣은 순서로 하나를 꺼낸다. 없으면 거짓이다.
    bool Pop(AnimationCompositionNotice& out) noexcept;

private:
    Array<AnimationCompositionNotice> notices_;
    usize heldEnded_ = 0;
};

} // namespace rocks::animation_composition_detail
