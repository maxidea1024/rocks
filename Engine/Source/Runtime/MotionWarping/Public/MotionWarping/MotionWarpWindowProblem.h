#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <MotionWarping/MotionWarpWindow.h>

namespace rocks {

// 틀린 설정은 아니지만 뜻대로 되지 않는 구간의 까닭이다(Docs/Design/MotionWarping 2.1절 "검증").
// 고르는 재생 설정에 따라 달라지므로 쿠킹은 막지 않고, 재생하는 쪽이 경고한다.
enum class MotionWarpWindowProblem : uint8 {
    None = 0,
    // 구간을 지나는 첫 트랙의 클립에 root motion이 켜져 있지 않다. 고칠 움직임이 없다.
    NoRootMotion = 1,
    // 움직임이 끝난 뒤에 구간이 끝난다. 목표에 닿지 않는다.
    EndsAfterMotion = 2
};

// 재생이 root motion을 더 쓰지 않는 타임라인 위치(초)다. 자동 블렌드 아웃이 시작하는
// 자리이고, autoBlendOut이 거짓이거나 rate가 0이면 컴포지션의
// 길이다(MotionWarpAnimation::MotionEnd).
//
// 인자: rate는 타임라인이 흐르는 배율(컴포지션의 rateScale × 재생 배율)이다. 섹션의 연결과 시간
// 늘이기는 보지 않는다. 앞으로 재생하는 것으로 보고 rate의 부호는 쓰지 않는다. 거꾸로 재생하면
// 구간이 움직임을 고치지 않으므로(3.1절) 이 값에 뜻이 없다.
ROCKS_MOTIONWARPING_API float FindMotionWarpMotionEnd(const AnimationCompositionData& composition,
                                                      double rate, bool autoBlendOut) noexcept;

// window가 뜻대로 되지 않는 까닭 하나다. motionEnd는 FindMotionWarpMotionEnd의 값이다.
//
// 사용 예:
//   const float motionEnd = FindMotionWarpMotionEnd(data, data.rateScale, data.autoBlendOut);
//   for (const MotionWarpWindow& window : windows) {
//       if (FindMotionWarpWindowProblem(data, window, motionEnd) != MotionWarpWindowProblem::None)
//       {
//           Log::Warning(...);
//       }
//   }
ROCKS_MOTIONWARPING_API MotionWarpWindowProblem
FindMotionWarpWindowProblem(const AnimationCompositionData& composition,
                            const MotionWarpWindow& window, float motionEnd) noexcept;

} // namespace rocks
