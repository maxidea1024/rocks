#pragma once

#include <Animation/Composition/AnimationCompositionSegment.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 슬롯 하나에 들어갈 세그먼트 목록이다(UE FSlotAnimationTrack —
// Docs/Design/AnimationComposition 4.1절). 세그먼트는 앞에서부터 빈틈없이 이어진다.
ROCKS_STRUCT()
struct AnimationCompositionSlotTrack {
    ROCKS_GENERATED_BODY()

    explicit AnimationCompositionSlotTrack(Allocator& allocator) noexcept : segments(allocator) {
    }

    // 스켈레톤이 정의한 슬롯 이름이다(FindAnimationSlotGroup이 찾는 이름).
    ROCKS_PROPERTY() Name slot;
    ROCKS_PROPERTY() Array<AnimationCompositionSegment> segments;
};

} // namespace rocks
