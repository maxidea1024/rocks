#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 칠 layer 하나의 spline 감쇠 변조다(Docs/Design/Terrain 8.12.3절 — UE FModulateAlpha). 텍스처 한
// channel의 선형 값과 layer info의 네 값(TerrainLayerInfo::splineFalloffModulation*)이다.
//
// 사용 예:
//   TerrainSplineModulation modulation;
//   modulation.size = IntVec2(256, 256);
//   modulation.samples = ...; // 256 × 256개, 행 우선
//   const float alpha = modulation.Modulate(0.4f, vertex - terrainMinimum);
struct ROCKS_TERRAINTOOLS_API TerrainSplineModulation {
    // tiling의 절댓값이 이 이하면 변조하지 않는다(UE_SMALL_NUMBER).
    static constexpr float MinTiling = 1.0e-8f;

    IntVec2 size;
    Array<float> samples{TerrainAllocator()};
    float tiling = 1.0f;
    float bias = 0.5f;
    float scale = 1.0f;

    // 값을 쓸 수 있는지다: 크기가 양수고 samples의 수가 맞다.
    bool IsValid() const noexcept;

    // tiling이 0에 가깝거나 유한하지 않은지다. 그러면 Modulate를 부르지 않는다.
    bool HasBadTiling() const noexcept;

    // 감쇠 값 alpha(0–1)에 정점의 텍스처 값을 더한다: clamp(alpha + (값 − bias) · scale, 0, 1).
    // vertex는 지형의 최소 정점에서 잰 정점이다(음수가 아니다). 텍스처는 tiling만큼 되풀이하고
    // 이웃 네 점을 쌍선형으로 읽는다. 마지막 줄은 반대쪽으로 돌지 않는다(UE). IsValid이고
    // HasBadTiling이 거짓이어야 한다(계약).
    float Modulate(float alpha, IntVec2 vertex) const noexcept;
};

} // namespace rocks
