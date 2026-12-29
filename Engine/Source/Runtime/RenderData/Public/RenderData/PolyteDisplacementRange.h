#pragma once

#include <RenderData/RenderMaterialDesc.h>

namespace rocks::render {

// 변위가 표면을 밀 수 있는 길이의 양 끝이다(Docs/Design/Polyte 9.2절). 인스턴스 배율 1의 cm이다.
// 0을 늘 담는다: 약해진 변위는 0으로 간다.
struct PolyteDisplacementRange {
    float low = 0.0f;
    float high = 0.0f;

    // 바탕 표면에서 가장 멀리 가는 거리다.
    constexpr float Reach() const noexcept {
        return -low > high ? -low : high;
    }
};

constexpr PolyteDisplacementRange
PolyteDisplacementRangeOf(const RenderMaterialDisplacement& displacement) noexcept {
    const float bottom = -displacement.center * displacement.magnitude;
    const float top = (1.0f - displacement.center) * displacement.magnitude;
    const float low = bottom < top ? bottom : top;
    const float high = bottom < top ? top : bottom;
    return PolyteDisplacementRange{low < 0.0f ? low : 0.0f, high > 0.0f ? high : 0.0f};
}

} // namespace rocks::render
