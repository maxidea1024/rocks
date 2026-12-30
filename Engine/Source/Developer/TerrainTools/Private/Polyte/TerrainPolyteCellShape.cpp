// 구멍이 지나는 quad 자르기(Docs/Design/Terrain 16.4절).
#include "TerrainPolyteCellShape.h"

#include <Terrain/Layers/TerrainHoleWeight.h>

namespace rocks {

namespace {

constexpr int32 PolyteCellMinPoints = 3;

bool IsPolyteCornerSolid(uint8 weight) noexcept {
    return weight <= TerrainHoleWeightThreshold;
}

} // namespace

TerrainPolyteCellShape TerrainPolyteCellShape::Full() noexcept {
    TerrainPolyteCellShape shape;
    for (int32 corner = 0; corner < CornerCount; ++corner) {
        shape.Add(corner);
    }

    return shape;
}

TerrainPolyteCellShape TerrainPolyteCellShape::Cut(const uint8 (&weights)[CornerCount]) noexcept {
    // 부채꼴의 중심을 대각선 위의 모서리에 둔다. 그래야 자른 quad도 되도록 같은 대각선으로 접힌다.
    constexpr int32 Starts[CornerCount] = {0, 2, 1, 3};
    TerrainPolyteCellShape shape;
    int32 start = 0;
    while (start < CornerCount && !IsPolyteCornerSolid(weights[Starts[start]])) {
        ++start;
    }

    if (start == CornerCount) {
        return shape;
    }

    for (int32 step = 0; step < CornerCount; ++step) {
        const int32 corner = (Starts[start] + step) % CornerCount;
        const uint8 weight = weights[corner];
        const uint8 next = weights[(corner + 1) % CornerCount];
        const bool isSolid = IsPolyteCornerSolid(weight);
        if (isSolid) {
            shape.Add(corner);
        }

        // 남는 쪽의 weight가 문턱과 같으면 자른 자리가 그 모서리다.
        const bool isCrossed = isSolid != IsPolyteCornerSolid(next);
        if (isCrossed && (isSolid ? weight : next) != TerrainHoleWeightThreshold) {
            shape.Add(CornerCount + corner);
        }
    }

    if (shape.count_ < PolyteCellMinPoints) {
        shape.count_ = 0;
    }

    return shape;
}

} // namespace rocks
