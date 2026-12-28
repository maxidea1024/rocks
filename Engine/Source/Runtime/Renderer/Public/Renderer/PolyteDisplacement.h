#pragma once

#include <Base/Types.h>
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

// 밀릴 수 있는 길이의 양 끝이다. 0을 늘 담는다: 약해진 변위는 0으로 간다.
struct PolyteDisplacementRange {
    float low = 0.0f;
    float high = 0.0f;

    // 바탕 표면에서 가장 멀리 가는 거리다.
    float Reach() const noexcept {
        return -low > high ? -low : high;
    }
};

ROCKS_RENDERER_API PolyteDisplacementRange
PolyteDisplacementRangeOf(const RenderMaterialDisplacement& displacement) noexcept;

// pixelsPerCentimeter는 view 깊이 1 cm(직교면 어디든)에 있는 1 cm의 픽셀 수다.
//
// 사용 예:
//   const PolyteDisplacementRow row = MakePolyteDisplacementRow(material.displacement, pixels);
ROCKS_RENDERER_API PolyteDisplacementRow MakePolyteDisplacementRow(
    const RenderMaterialDisplacement& displacement, float pixelsPerCentimeter) noexcept;

} // namespace rocks::render
