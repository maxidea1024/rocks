#pragma once

#include <Base/Types.h>

namespace rocks {

// Erosion의 값이다(Docs/Design/Terrain 8.9.5절).
struct TerrainErosionRule {
    // 도구 세기와 펜 압력을 곱한 값이다.
    float strength = 0.3f;
    // 이웃과의 낙차가 이보다 커야 흙이 움직인다(16 bit 높이 단위).
    int32 threshold = 64;
    // 되풀이하는 횟수다. 더 움직일 흙이 없으면 먼저 끝난다.
    int32 iterations = 28;
};

} // namespace rocks
