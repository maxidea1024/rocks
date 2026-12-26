#pragma once

#include <Base/Types.h>

namespace sandbox::mountain {

// 산맥 지형의 칠 layer다. 값은 MountainTerrain::weights의 번호다.
enum class MountainLayer : rocks::uint8 {
    // 풀이다. 다른 layer가 덮지 않은 곳이다.
    Grass,
    // 자갈이다. 흙이 쌓인 비탈 아래와 물이 모이는 골짜기다.
    Scree,
    // 바위다. 가파른 곳이다.
    Rock,
    // 눈이다. 높고 완만한 곳이다.
    Snow,
};

inline constexpr rocks::usize MountainLayerCount = 4;

} // namespace sandbox::mountain
