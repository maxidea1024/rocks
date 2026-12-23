#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBlendOutTime.h>
#include <AnimationRuntime/Composition/AnimationCompositionEnd.h>
#include <AnimationRuntime/Composition/AnimationCompositionPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <AnimationRuntime/Composition/AnimationCompositionStart.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>

// 컴포지션의 위치 계산이다(Docs/Design/AnimationComposition 5.1–5.3절). 상태가 없고, 섹션을 떠나는
// 시간을 모두 같은 식으로 구하므로 경과 시간을 어떻게 나눠 불러도 결과가 이어진다.
//
// 공통 계약(ROCKS_ASSERT): start.section은 timeline의 섹션이고 start.position은 그 범위 안이다.
// 배율과 경과 시간은 유한하고 경과 시간은 0 이상이다.
// 스레드: timeline을 읽기만 한다.
namespace rocks {

class AnimationCompositionTimeline;

// start에서 elapsed초 지난 위치다. 섹션이 끝나는 순간에는 이미 다음 섹션에 있다. 할당하지 않는다.
//
// 사용 예:
//   AnimationCompositionStart start;
//   start.rate = playRate * rateScale;
//   const auto now = LocateAnimationComposition(timeline, start, elapsed);
//   if (now.reachedEnd) { ... }
ROCKS_ANIMATIONRUNTIME_API AnimationCompositionPosition
LocateAnimationComposition(const AnimationCompositionTimeline& timeline,
                           const AnimationCompositionStart& start, double elapsed) noexcept;

// 경과 시간 from(포함)부터 to(제외)까지 지나간 부분을 섹션 경계에서 나눠 순서대로 out 뒤에
// 덧붙인다. 배율이 0이거나 이미 끝에 닿았으면 덧붙이지 않는다.
//
// 결과: 모두 담았으면 참, maxRanges개에서 잘렸으면 거짓이다. 할당 실패는 그 오류이고 out 내용은
// 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<bool>
CollectAnimationCompositionRanges(const AnimationCompositionTimeline& timeline,
                                  const AnimationCompositionStart& start, double from, double to,
                                  uint32 maxRanges, Array<AnimationCompositionRange>& out) noexcept;

// start에서 재생하면 끝에 닿는 시간이다. 반복에 들어가거나 배율이 0이면 없다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Optional<AnimationCompositionEnd>
FindAnimationCompositionEnd(const AnimationCompositionTimeline& timeline,
                            const AnimationCompositionStart& start) noexcept;

// end에 닿는 재생이 스스로 블렌드 아웃하는 시간이다(5.3절 표). 마지막 섹션에 들어가기 전에는
// 시작하지 않는다.
//
// 인자: blendTime은 블렌드 아웃 시간(초, 0 이상), triggerTime은
// AnimationComposition::blendOutTriggerTime이다.
ROCKS_ANIMATIONRUNTIME_API AnimationCompositionBlendOutTime FindAnimationCompositionBlendOut(
    const AnimationCompositionEnd& end, float blendTime, float triggerTime) noexcept;

} // namespace rocks
