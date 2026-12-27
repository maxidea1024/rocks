#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

// 한 번의 진행에서 세는 바퀴 수의 상한이다. 더 돌았으면 끝 시간은 맞지만 이벤트와 root motion은
// 이만큼만 낸다.
inline constexpr int32 MaxClipTravelLoops = 1000;

// ClipTravel::loops에 남길 바퀴 수다. 돈 바퀴가 아주 많으면 상한에서 자른다.
inline int32 CountClipTravelLoops(double laps) noexcept {
    constexpr double Most = static_cast<double>(MaxClipTravelLoops);
    return static_cast<int32>(math::Clamp(laps, -Most, Most));
}

// 재생 하나가 한 번의 진행에서 클립을 지나간 구간이다. 시작과 끝 시간을 그대로 두므로 다음 진행이
// 같은 값에서 이어지고, 두 진행의 사이에서 이벤트를 잃거나 두 번 내지 않는다.
//
// 예(1초 클립): 0.75초에서 앞으로 0.5초를 반복 재생하면 {0.75, 0.25, 1}이고, 0.25초에서 뒤로
// 0.5초면 {0.25, 0.75, -1}이다. 반복 없이 0.25초에서 0.75초면 {0.25, 0.75, 0}이다.
struct ClipTravel {
    // 클립 시간(초)이다. 0에서 클립 길이까지다.
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    // 끝에서 처음으로 넘어간 횟수다. 거꾸로 재생해 처음에서 끝으로 넘어갔으면 음수다. 0이면
    // startSeconds에서 endSeconds로 바로 간 것이다.
    int32 loops = 0;

    // 시간이 움직였는지다.
    bool Moved() const noexcept {
        return loops != 0 || startSeconds != endSeconds;
    }
};

// 클립 시간 seconds에서 moveSeconds만큼 진행한 구간이다. 끝을 넘으면 loop일 때 반대쪽 끝에서
// 이어지고, 아니면 끝에서 멈춘다. 끝에 딱 닿으면 넘어가지 않고 끝에 남는다. 길이가 0이면 0에
// 머문다.
//
// 사용 예:
//   const ClipTravel travel = MoveClipTime(time, delta * rate, clip.playLength, looping);
//   time = travel.endSeconds;
//   ExtractClipEvents(clip.events.View(), clip.playLength, travel, hits);
//
// 계약(ROCKS_ASSERT): seconds는 0에서 length 사이고 length는 0 이상이다. moveSeconds는 NaN이
// 아니다.
ROCKS_ANIMATIONRUNTIME_API ClipTravel MoveClipTime(double seconds, double moveSeconds,
                                                   double length, bool loop) noexcept;

// 클립 시간 seconds에서 정해진 시간 target까지 간 구간이다. 재생 시간을 값으로 주는 표본이
// 쓴다(Docs/Design/AnimationGraph 14.6절). 반복이면 가까운 쪽으로 간다. 차이가 길이의 절반보다 크면
// 끝을 돌아서 간 것으로 본다(UE GetEffectiveDeltaTime). 반복에서 0과 length는 같은 자리라 그 사이는
// 움직임이 없다. 구간의 끝은 늘 target이다.
//
// 예(1초 클립, 반복): 0.75에서 0.25로 가면 {0.75, 0.25, 0}이고, 0.875에서 0.125면 {0.875, 0.125,
// 1}, 0.125에서 0.875면 {0.125, 0.875, -1}이다.
//
// 계약(ROCKS_ASSERT): 두 시간은 0에서 length 사이다.
ROCKS_ANIMATIONRUNTIME_API ClipTravel TravelClipTo(double seconds, double target, double length,
                                                   bool loop) noexcept;

} // namespace rocks
