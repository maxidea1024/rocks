#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkerTrack.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 맞지 않는 표본이 없다는 번호다(AnimationBlendMarkers::mismatchedSample).
inline constexpr uint32 NoAnimationBlendSample = NumericLimits<uint32>::Max();

// 애니메이션 블렌드의 클립을 동기 마커로 맞추는 자료다(Docs/Design/AnimationBlend 6.2절). 마커가
// 있는 클립의 이름 순서가 모두 한 공통 순서의 반복일 때만 만들어진다. [L, R], [R, L], [L, R, L,
// R]의 공통 순서는 [L, R]이다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
struct AnimationBlendMarkers {
    explicit AnimationBlendMarkers(Allocator& allocator) noexcept
        : tracks(allocator), seconds(allocator) {
    }

    // 마커로 맞출 클립이 있는지다.
    bool IsUsable() const noexcept {
        return period > 0;
    }

    // AnimationBlendData::clips와 같은 순서다. 마커를 쓰지 않으면 비어 있다.
    Array<AnimationBlendMarkerTrack> tracks;
    // 마커의 클립 시간(초)이다. 클립마다 이어져 있고 시간 순서다.
    Array<double> seconds;
    // 공통 순서의 길이다. 0이면 마커를 쓰지 않는다.
    uint32 period = 0;
    // 순서가 앞의 표본과 맞지 않는 첫 표본이다. 이 값이 있으면 마커를 쓰지 않는다. 재생하는 쪽이
    // 로드할 때 한 번 알린다.
    uint32 mismatchedSample = NoAnimationBlendSample;
};

// 움직이는 표본이 쓰는 클립의 마커로 out을 만든다. 이름이 같고 시간이 거의 같은 이웃 마커는 하나로
// 본다. 클립의 처음과 끝에 놓인 같은 이름의 두 마커도 하나다.
//
// 인자: samples의 클립 번호는 clips의 범위 안이다.
// 오류: 할당 실패. 순서가 맞지 않는 것은 오류가 아니다(mismatchedSample). 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildAnimationBlendMarkers(Span<const AnimationBlendSample> samples,
                           Span<const SharedAnimationClip> clips,
                           AnimationBlendMarkers& out) noexcept;

} // namespace rocks
