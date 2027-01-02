#pragma once

#include <Base/Types.h>
#include <RenderData/PolyteDisplacementRange.h>
#include <RenderData/RenderMaterialDesc.h>

// 변위 섹션 하나가 view 하나에서 쓰는 값이다(Docs/Design/Polyte 9.2절, UE CalcDisplacementFadeSizes
// — 셰이더는 Polyte/PolyteDisplacement.rsh).
namespace rocks::render {

struct PolyteDisplacementRow {
    // 높이 1과 0 사이의 길이(인스턴스 배율 1의 cm)와, 밀지 않는 높이다.
    float magnitude = 0.0f;
    float center = 0.0f;
    // 변위가 약해지기 시작하는 view 깊이와 사라지는 깊이(cm, 직교면 1과 견준다)다. 인스턴스 배율
    // 1의 값이다.
    float fadeStart = 0.0f;
    float fadeEnd = 0.0f;
};

// 약해지지 않는 변위의 두 깊이다.
inline constexpr float PolyteNoDisplacementFade = 1.0e30f;

// pixelsPerCentimeter는 view 깊이 1 cm(직교면 어디든)에 있는 1 cm의 픽셀 수다.
//
// 사용 예:
//   const PolyteDisplacementRow row = MakePolyteDisplacementRow(material.displacement, pixels);
ROCKS_RENDERER_API PolyteDisplacementRow MakePolyteDisplacementRow(
    const RenderMaterialDisplacement& displacement, float pixelsPerCentimeter) noexcept;

// 변위가 사라지는 깊이다(Docs/Design/Polyte 9.4.2절). 인스턴스 배율이 1이고 거리 1 cm에 있는 1 cm가
// 픽셀 하나인 view의 cm라, 다른 view에서는 그 픽셀 수를 곱한다. 사라지지 않으면 0이다. 그림자는
// 변위가 사라지면 가장 안쪽으로 가므로(9.2절), 가장 안쪽이 바탕 표면이 아니면 음수로 알린다.
ROCKS_RENDERER_API float PolyteFlatDepthOf(const RenderMaterialDisplacement& displacement) noexcept;

} // namespace rocks::render
