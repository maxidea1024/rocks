#pragma once

#include <Base/Types.h>
#include <Core/Math/RandomStream.h>

namespace rocks {

// 편차가 있는 시간이다(UE FStateTreeRandomTimeDuration — Docs/Design/StateTree 9.11절). 0.01초
// 단위 uint16 두 개로 담아 0–655.35초를 나타낸다. 편차는 시간의 양쪽으로 같다.
//
// 사용 예:
//   StateTreeRandomDuration delay;
//   delay.Set(1.5f, 0.5f);
//   const float seconds = delay.Draw(random);  // 1.0 이상 2.0 이하
struct ROCKS_STATETREE_API StateTreeRandomDuration {
    // 1초의 단위 수다.
    static constexpr float UnitsPerSecond = 100.0f;
    // 담을 수 있는 가장 긴 시간(초)이다.
    static constexpr float MaxSeconds = 655.35f;

    // seconds를 담을 수 있는지다(NaN·무한·음수는 거짓).
    static constexpr bool CanHold(float seconds) noexcept {
        return seconds >= 0.0f && seconds <= MaxSeconds;
    }

    // 두 값(초)을 가장 가까운 단위로 넣는다. CanHold인 값만 받는다.
    void Set(float durationSeconds, float varianceSeconds) noexcept;

    // 둘 다 0이다(지연 없음). 0.005초보다 짧은 시간도 0이 된다.
    constexpr bool IsEmpty() const noexcept {
        return duration == 0 && variance == 0;
    }

    // [max(0, 시간 − 편차), 시간 + 편차]의 균등한 시간(초)을 뽑는다. 편차가 0이어도 random을
    // NextInt32InRange 한 번만큼 쓴다.
    float Draw(RandomStream& random) const noexcept;

    friend constexpr bool operator==(const StateTreeRandomDuration&,
                                     const StateTreeRandomDuration&) noexcept = default;

    uint16 duration = 0;
    uint16 variance = 0;
};

} // namespace rocks
