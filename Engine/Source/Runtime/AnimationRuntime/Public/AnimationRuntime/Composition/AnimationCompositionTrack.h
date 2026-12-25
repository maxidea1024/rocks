#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>

namespace rocks {

// 슬롯 트랙 하나의 재생 자료다(Docs/Design/AnimationComposition 4.5절).
struct AnimationCompositionTrack {
    explicit AnimationCompositionTrack(Allocator& allocator) noexcept : segments(allocator) {
    }

    Name slot;
    // 트랙의 모든 세그먼트가 쓰는 가산 종류다. 세그먼트가 없으면 None이다.
    AdditiveType additiveType = AdditiveType::None;
    // 트랙 길이(초)다. 컴포지션보다 짧으면 그 뒤에는 마지막 pose를 유지한다.
    double length = 0.0;
    // 타임라인 순서다. 빈틈 없이 이어진다.
    Array<AnimationCompositionPlacedSegment> segments;
};

} // namespace rocks
