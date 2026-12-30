#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Sculpt/TerrainErosionRule.h>
#include <TerrainTools/Sculpt/TerrainFlattenRule.h>
#include <TerrainTools/Sculpt/TerrainFlattenTarget.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>
#include <TerrainTools/Sculpt/TerrainNoiseMode.h>
#include <TerrainTools/Sculpt/TerrainRainRule.h>

namespace rocks {

// 높이를 고치는 도구의 식이다(Docs/Design/Terrain 8.3절, 8.9.2절, 8.9.5절 — UE
// LandscapeEdModePaintTools.cpp, LandscapeEdModeErosionTools.cpp). 붓 값만큼 높이 격자를 제자리에서
// 바꾸고, 붓 값이 0인 정점은 그대로 둔다. 침식 둘만 흙이 붓 바깥으로 한 정점 흘러간다. World를
// 모르므로 에디터, 명령줄, 시험이 같은 식을 쓴다.
//
// 격자는 붓 사각형을 덮어야 한다. RaiseClay, SmoothDetail, Erode, ErodeByRain은 사방 한 정점 더
// 넓어야 한다(계약).
// strength는 도구 세기와 펜 압력을 곱한 값이다.
//
// 사용 예:
//   const float amount = TerrainSculpt::RaiseAmount(0.3f, 2048.0f, 100.0, seconds);
//   TerrainSculpt::Raise(brush, amount, isShiftDown, grid);
//
// 스레드: 상태가 없다. 서로 다른 격자는 여러 스레드에서 함께 고쳐도 된다.
struct ROCKS_TERRAINTOOLS_API TerrainSculpt {
    // 초가 이보다 크면 이 값으로 본다. 화면이 느릴 때 한 번에 너무 많이 바뀌지 않게 한다.
    static constexpr double MaxSeconds = 0.1;
    // 이보다 작은 붓은 Noise가 약해진다(cm — UE MaximumValueRadius).
    static constexpr float FullNoiseRadius = 10000.0f;

    // 세기 1이 붓만 한 반구가 되는 배율이다(UE FHeightmapToolTarget::StrengthMultiplier). 반경은
    // cm다. scale이 0이면 0이다.
    static float StrengthScale(float brushRadius, double scaleZ) noexcept;

    // Raise와 RaiseClay가 seconds 동안 옮기는 양(16 bit 높이 단위)이다.
    static float RaiseAmount(float strength, float brushRadius, double scaleZ,
                             double seconds) noexcept;

    // amount만큼 올린다. isLowering이면 내린다. amount가 1보다 작으면 1이고 0 이하이면 아무것도
    // 바꾸지 않는다.
    static void Raise(const TerrainBrushValues& brush, float amount, bool isLowering,
                      TerrainHeightGrid& grid) noexcept;

    // 붓 아래의 평균 평면을 법선 쪽으로 amount만큼 밀어 채운다. 튀어나온 곳은 그대로다. scale은
    // 지형의 World scale이다. 오류: 할당 실패(격자는 그대로다).
    static Result<void> RaiseClay(const TerrainBrushValues& brush, float amount, bool isLowering,
                                  const Vec3d& scale, TerrainHeightGrid& grid) noexcept;

    // 높이 0 쪽으로 당긴다(edit layer의 변화를 지운다).
    static void Erase(const TerrainBrushValues& brush, float strength,
                      TerrainHeightGrid& grid) noexcept;

    // 둘레 kernelRadius 정점의 평균 쪽으로 당긴다. 오류: 할당 실패(격자는 그대로다).
    static Result<void> Smooth(const TerrainBrushValues& brush, float strength, int32 kernelRadius,
                               TerrainHeightGrid& grid) noexcept;

    // 고주파를 없앤 높이 쪽으로 당긴다. detailScale(0–0.99)이 클수록 매끈하다. 오류: 할당
    // 실패(격자는 그대로다).
    static Result<void> SmoothDetail(const TerrainBrushValues& brush, float strength,
                                     float detailScale, TerrainHeightGrid& grid) noexcept;

    // target 쪽으로 당긴다.
    static void Flatten(const TerrainBrushValues& brush, float strength,
                        const TerrainFlattenRule& rule, const TerrainFlattenTarget& target,
                        TerrainHeightGrid& grid) noexcept;

    // 잡음을 더한다. amount는 가장 큰 진폭(16 bit 높이 단위 — NoiseAmount)이고 noiseScale은 무늬
    // 하나의 정점 수다.
    static void AddNoise(const TerrainBrushValues& brush, float amount, TerrainNoiseMode mode,
                         float noiseScale, TerrainHeightGrid& grid) noexcept;

    // 세기와 붓 반경(cm)에서 AddNoise의 진폭을 구한다.
    static float NoiseAmount(float strength, float brushRadius, double scaleZ) noexcept;

    // 정점 하나의 잡음이다(네 옥타브를 더한 값 — UE FNoiseParameter::Sample의 진폭 1). 음수 좌표는
    // 절댓값을 쓴다. noiseScale은 0(잡음 없음)이거나 1 이상이다.
    static float SampleNoise(int32 x, int32 y, float noiseScale) noexcept;

    // 가파른 곳의 흙을 낮은 이웃으로 옮긴다(열 침식). softness는 정점마다의 무름이고 붓 값과 번호가
    // 같다. 1이면 그대로 깎이고 0 이하면 깎이지 않는다. 비어 있으면 모두 1이다.
    //
    // UE처럼 표면을 거칠게 하려면 이어서 AddNoise(brush, ErosionNoiseAmount(…), …)를 부른다.
    static void Erode(const TerrainBrushValues& brush, const TerrainErosionRule& rule,
                      Span<const float> softness, TerrainHeightGrid& grid) noexcept;

    // Erosion이 더하는 잡음의 진폭이다. brushRadius는 cm다.
    static float ErosionNoiseAmount(int32 threshold, float strength, float brushRadius) noexcept;

    // 비를 내려 물길을 판다(물 침식). 비는 붓 값이 1인 정점에만 온다. 오류: 할당 실패(격자는
    // 그대로다).
    static Result<void> ErodeByRain(const TerrainBrushValues& brush, const TerrainRainRule& rule,
                                    TerrainHeightGrid& grid) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
