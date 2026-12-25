#pragma once

#include <AnimationRuntime/SharedAnimationClip.h>

namespace rocks::composition_test {

// 시험이 채울 빈 클립이다. 실패하면 data가 비어 있다.
inline SharedAnimationClip NewCompositionClip(Allocator& allocator) noexcept {
    SharedAnimationClip clip;
    auto data = SharedPtr<AnimationClipData>::TryMake(allocator, allocator);
    if (data) {
        clip.data = data.Value();
    }

    return clip;
}

// 재생 자료에 넣은 클립 데이터를 고친다. 시험은 NewCompositionClip으로 만든 것만 고치므로 원래
// const가 아닌 객체다.
inline AnimationClipData& EditClip(const SharedAnimationClip& clip) noexcept {
    return const_cast<AnimationClipData&>(*clip.data);
}

} // namespace rocks::composition_test
