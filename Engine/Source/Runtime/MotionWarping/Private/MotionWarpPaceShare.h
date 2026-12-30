#pragma once

#include "MotionWarpPiece.h"

#include <MotionWarping/MotionWarpPace.h>

namespace rocks {

// 빠르기 하나가 오차를 고치기 시작하는 자리와 마치는 자리다(타임라인 초).
struct MotionWarpPaceSpan {
    float begin = 0.0f;
    float end = 0.0f;
};

MotionWarpPaceSpan FindPaceSpan(const MotionWarpPace& pace, const MotionWarpStep& step) noexcept;

// 이 구간의 회전이 rotationPace를 쓰는지다.
bool UsesRotationPace(const MotionWarpEventSettings& settings) noexcept;

// 이동의 오차 가운데 이 조각에서 고칠 비율(0–1)이다. pace는 translationPace나 sidewaysPace이고,
// follows는 Automatic이 애니메이션을 따라가는지다.
double TranslationShare(const MotionWarpStep& step, const MotionWarpPace& pace, bool follows,
                        const MotionWarpPiece& piece) noexcept;

// pace가 구간의 끝보다 먼저 마치고, 이 조각이 고치기 시작한 뒤인지다. 이때 밀려난 만큼은 남은
// 구간에 따로 나눠 고친다(3.8절).
bool SpreadsDisplacement(const MotionWarpStep& step, const MotionWarpPace& pace,
                         const MotionWarpPiece& piece) noexcept;

// 회전의 오차 가운데 이 조각에서 고칠 비율(0–1)이다. 속도의 상한은 보지 않는다.
double RotationShare(const MotionWarpStep& step, const MotionWarpPiece& piece) noexcept;

// pace가 지나는 동안의 이동이나 회전을 Automatic이 따라갈 수 있는지다(3.3, 3.8절).
bool FollowsMotion(const MotionWarpStep& step, const MotionWarpPace& pace,
                   const MotionWarpAnimation& animation, const MotionWarpFrame& frame) noexcept;
bool FollowsTurn(const MotionWarpStep& step, const MotionWarpAnimation& animation,
                 const MotionWarpFrame& frame) noexcept;

} // namespace rocks
