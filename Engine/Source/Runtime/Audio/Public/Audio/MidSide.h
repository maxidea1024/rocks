#pragma once

#include <Platform/PlatformMath.h>

// mid-side 배율이다(Docs/Design/AudioSystem 3.57.43·3.72.4절 — UE FMidSideNode·
// FSourceEffectMidSideSpreader). SoundGraph 노드와 소리 효과가 함께 쓴다.
//
// 사용 예:
//   const MidSideGains gains = MakeMidSideGains(0.5f, false); // mid 1, side 1
namespace rocks::audio {

inline constexpr double MidSideSquareRootTwo = 1.4142135623730951;
inline constexpr double MidSideHalfPi = 1.5707963267948966;

struct MidSideGains {
    double mid = 1.0;
    double side = 1.0;
};

// spread(0이면 mid만, 1이면 side만)는 [0, 1]로 자른다. m = √2·cos(spread·π/2), s =
// √2·sin(spread·π/2) 이고, equalPower가 아니면 [0, 1]로 자른다.
inline MidSideGains MakeMidSideGains(float spread, bool equalPower) noexcept {
    spread = spread < 0.0f ? 0.0f : (spread > 1.0f ? 1.0f : spread);
    const double angle = static_cast<double>(spread) * MidSideHalfPi;
    double mid = MidSideSquareRootTwo * platform::PlatformMath::Cos(angle);
    double side = MidSideSquareRootTwo * platform::PlatformMath::Sin(angle);
    if (!equalPower) {
        mid = mid < 0.0 ? 0.0 : (mid > 1.0 ? 1.0 : mid);
        side = side < 0.0 ? 0.0 : (side > 1.0 ? 1.0 : side);
    }

    return {mid, side};
}

} // namespace rocks::audio
