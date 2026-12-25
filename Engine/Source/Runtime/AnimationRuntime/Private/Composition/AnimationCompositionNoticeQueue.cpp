#include <AnimationRuntime/Composition/AnimationCompositionNoticeQueue.h>
#include <Core/Assert.h>

namespace rocks::animation_composition_detail {

Result<void> AnimationCompositionNoticeQueue::Reserve(usize count) noexcept {
    return notices_.TryEnsureCapacity(notices_.Size() + heldEnded_ + count);
}

void AnimationCompositionNoticeQueue::HoldEnded() noexcept {
    ++heldEnded_;
    ROCKS_ASSERT(notices_.Capacity() >= notices_.Size() + heldEnded_);
}

Result<void>
AnimationCompositionNoticeQueue::Push(const AnimationCompositionNotice& notice) noexcept {
    ROCKS_ASSERT(notice.kind != AnimationCompositionNoticeKind::Ended);
    if (auto reserved = Reserve(1); !reserved) {
        return reserved;
    }

    return notices_.TryPushBack(notice);
}

void AnimationCompositionNoticeQueue::PushEnded(const AnimationCompositionNotice& notice) noexcept {
    ROCKS_ASSERT(notice.kind == AnimationCompositionNoticeKind::Ended && heldEnded_ > 0);
    --heldEnded_;
    // 잡아 둔 자리라 실패하지 않는다.
    const auto pushed = notices_.TryPushBack(notice);
    ROCKS_ASSERT(pushed.IsOk());
}

bool AnimationCompositionNoticeQueue::Pop(AnimationCompositionNotice& out) noexcept {
    if (notices_.IsEmpty()) {
        return false;
    }

    usize first = 0;
    for (usize index = 1; index < notices_.Size(); ++index) {
        if (notices_[index].kind < notices_[first].kind) {
            first = index;
        }
    }

    out = notices_[first];
    // 원소를 지우는 일은 실패하지 않는다.
    (void)notices_.TryRemoveAt(first);
    return true;
}

} // namespace rocks::animation_composition_detail
