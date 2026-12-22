#pragma once

#include "BakeMaterialBatch.h"

#include <Base/Types.h>

// 칸 하나의 표본점이다(Docs/Design/Ignis 14.9.3절 "칸 값"). 정점 단계와 정점 묶음은 정점 하나,
// 격자 묶음의 픽셀 단계는 삼각형 꼭짓점 셋과 무게중심이다.
namespace rocks::bake_material {

struct BakeSupplySample {
    // 메시 정점 번호다(하나면 [0]만 쓴다).
    uint32 vertices[BakeMaterialCorners] = {};
    // 참이면 꼭짓점 셋을 보간한다.
    bool interpolated = false;
    float b1 = 0.0f;
    float b2 = 0.0f;

    // fetch(정점 번호)의 표본점 값이다. 식의 순서는 평가기의 보간(EvalInterpolateLane)과 같다.
    template <typename Fetch>
    auto Evaluate(Fetch fetch) const noexcept {
        const auto v0 = fetch(vertices[0]);
        if (!interpolated) {
            return v0;
        }

        const auto v1 = fetch(vertices[1]);
        const auto v2 = fetch(vertices[2]);
        return (v0 + (v1 - v0) * b1) + (v2 - v0) * b2;
    }
};

} // namespace rocks::bake_material
