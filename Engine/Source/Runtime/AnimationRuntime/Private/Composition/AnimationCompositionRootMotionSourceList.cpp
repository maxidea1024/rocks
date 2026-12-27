#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

Result<void> AnimationCompositionRootMotionSourceList::TryAppend(
    AnimationCompositionHandle handle, const AnimationCompositionPlaySource& source,
    Span<const AnimationCompositionRange> ranges, bool isActive,
    const Transform3f& motion) noexcept {
    auto data = SharedRef<const AnimationCompositionData>::TryFrom(source.data);
    auto binding = SharedRef<const AnimationCompositionBinding>::TryFrom(source.binding);
    ROCKS_ASSERT(data.IsOk() && binding.IsOk());
    if (auto reserved = sources_.TryEnsureCapacity(sources_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto copied = ranges_.TryAppend(ranges); !copied) {
        return copied;
    }

    // 자리는 위에서 잡았다. ranges는 길이만 맞고 자리는 Relink가 정한다.
    const auto added = sources_.TryPushBack(AnimationCompositionRootMotionSource{
        handle, data.Value(), binding.Value(), ranges, isActive, motion});
    ROCKS_ASSERT(added.IsOk());
    Relink();
    return Result<void>::Success();
}

void AnimationCompositionRootMotionSourceList::Truncate(usize count) noexcept {
    ROCKS_ASSERT(count <= sources_.Size());
    usize removed = 0;
    for (usize index = count; index < sources_.Size(); ++index) {
        removed += sources_[index].ranges.Size();
    }

    // 원소를 지우는 일은 실패하지 않는다.
    if (count != sources_.Size()) {
        (void)sources_.TryRemoveAt(count, sources_.Size() - count);
    }

    if (removed != 0) {
        (void)ranges_.TryRemoveAt(ranges_.Size() - removed, removed);
    }
}

void AnimationCompositionRootMotionSourceList::Relink() noexcept {
    const Span<const AnimationCompositionRange> all = ranges_.View();
    usize begin = 0;
    for (AnimationCompositionRootMotionSource& source : sources_) {
        const usize count = source.ranges.Size();
        source.ranges = all.Slice(begin, count);
        begin += count;
    }

    ROCKS_ASSERT(begin == all.Size());
}

} // namespace rocks
