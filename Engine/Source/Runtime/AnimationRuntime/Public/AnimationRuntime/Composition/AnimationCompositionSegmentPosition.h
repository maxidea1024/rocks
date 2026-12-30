#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>

namespace rocks {

// segment의 loop번째 반복에서 클립 시간 clipTime이 재생되는 타임라인 위치(초)다. 이벤트를 뽑을 때와
// 같은 방법으로 구하고 반올림한다(Docs/Design/AnimationComposition 8.1절). 쓰는 범위 밖의 시간은 그
// 반복의 가까운 끝이다. 배율이 음수면 clipTime이 클수록 앞의 위치다.
//
// 사용 예(클립의 구간 이벤트가 타임라인에서 차지하는 구간):
//   const float a = FindAnimationCompositionSegmentPosition(segment, loop, event.time);
//   const float b =
//       FindAnimationCompositionSegmentPosition(segment, loop, event.time + event.duration);
//   // 구간은 [Min(a, b), Max(a, b)]이고, 같으면 이 반복에서 쓰이지 않는 이벤트다.
//
// 계약(ROCKS_ASSERT): loop는 loopCount 미만이다. segment는 재생 자료의 것이다(길이 > 0, 배율 ≠ 0).
ROCKS_ANIMATIONRUNTIME_API float
FindAnimationCompositionSegmentPosition(const AnimationCompositionPlacedSegment& segment,
                                        uint32 loop, float clipTime) noexcept;

} // namespace rocks
