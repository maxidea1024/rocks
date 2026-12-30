#pragma once

namespace rocks::detail {

// 모든 플레이어를 흔들 때 거리로 줄이는 값이다(Docs/Design/Abilities 8.4절).
struct ShakeReach {
    // 거리(cm)에서의 배율 [0, 1]이다. 반경이 둘 다 0이면 늘 1이다(UE CalculateFalloffIntensity).
    double ScaleAt(double distance) const noexcept;

    double inner = 0.0;
    double outer = 0.0;
    double falloff = 1.0;
};

} // namespace rocks::detail
