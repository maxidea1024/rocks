#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>

namespace rocks {

struct AnimationCompositionTrack;

// 트랙의 한 위치에서 재생되는 클립 시간이다(Docs/Design/AnimationComposition 7.1절).
struct AnimationCompositionClipPosition {
    // AnimationCompositionTrack::segments의 번호다.
    uint32 segment = 0;
    // 세그먼트의 몇 번째 반복인지다(타임라인 순서, 0부터).
    uint32 loop = 0;
    // 클립 시간(초)이다. 세그먼트가 쓰는 범위 안이다.
    double seconds = 0.0;
};

// position(타임라인 초)에서 재생되는 클립 시간이다. 두 세그먼트나 두 반복이 만나는 시간에는 뒤의
// 것이고, atSectionEnd면 앞의 것이다. 트랙이 끝난 뒤에는 마지막 세그먼트의 끝이다. 할당하지 않는다.
//
// 사용 예:
//   if (const auto found = FindAnimationCompositionClip(track, position, false)) {
//       const uint32 clip = track.segments[found->segment].clip;
//       ... // composition.clips[clip]을 found->seconds에서 평가한다
//   }
//
// 인자: atSectionEnd는 position이 재생 중인 섹션의 끝과 같은지다. 재생 방향은 상관없다.
// 참이면 경계가 position보다 AnimationCompositionTimeTolerance까지 앞서도 만나는 시간으로 본다.
// 결과: 세그먼트가 없으면 비어 있다.
ROCKS_ANIMATIONRUNTIME_API Optional<AnimationCompositionClipPosition>
FindAnimationCompositionClip(const AnimationCompositionTrack& track, float position,
                             bool atSectionEnd) noexcept;

} // namespace rocks
