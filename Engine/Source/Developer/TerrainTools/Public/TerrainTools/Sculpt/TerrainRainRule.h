#pragma once

#include <Base/Types.h>
#include <TerrainTools/Sculpt/TerrainRainMode.h>

namespace rocks {

// Hydro Erosion의 값이다(Docs/Design/Terrain 8.9.5절).
struct TerrainRainRule {
    // 도구 세기와 펜 압력을 곱한 값이다.
    float strength = 0.3f;
    // 비의 양이다(16 bit 높이 단위 — 잡음의 진폭).
    float amount = 128.0f;
    TerrainRainMode mode = TerrainRainMode::Scattered;
    // 비 무늬 하나의 정점 수다. 0(잡음 없음)이거나 1 이상이다.
    float noiseScale = 60.0f;
    // 물이 나를 수 있는 흙의 비율이다(0–1). 클수록 많이 깎인다.
    float sedimentCapacity = 0.3f;
    // 되풀이하는 횟수다. 물이 다 마르면 먼저 끝난다.
    int32 iterations = 75;
};

} // namespace rocks
