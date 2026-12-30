#pragma once

#include <Core/Math/Vector2.h>
#include <IgnisCore/Estimate/BakeTexelPoint.h>

#include "BakeTexelTriangleReader.h"

namespace rocks::ignis {

// 라이트맵 표본점을 삼각형의 변에서 띄우는 거리(texel)다. 맞닿은 두 벽의 모서리에 점이 놓이면 옆
// 벽이 거리 0에 있어, 반올림에 따라 광선이 막히거나 새어 나간다. 어느 변이 면의 가장자리인지
// 가리지 않으므로 두 삼각형이 함께 쓰는 변 가까이의 점도 옮긴다.
inline constexpr double BakeTexelEdgeInset = 1.0 / 16;

// texel 하나와 겹친 삼각형에서 texel 중심과 가장 가까운 점이다.
struct BakeNearestTexelPoint {
    double distanceSquared = 0.0;
    uint32 triangle = 0;
    Vec2d point;
};

// 삼각형과 texel 사각형이 겹친 부분에서 중심과 가장 가까운 점이다. 겹치지 않으면 false다. triangle
// 번호는 채우지 않는다.
bool FindNearestBakeTexelPoint(const BakeTexelTriangle& triangle, uint32 x, uint32 y,
                               BakeNearestTexelPoint& out) noexcept;

// 할당 하나의 표본점을 만든다. 라이트맵 표본점(BakeTexelPoints)과 정적 그림자가 함께 쓴다. 결정적
// 부동소수점 상태에서 쓴다.
class BakeTexelPointMaker {
public:
    BakeTexelPointMaker(const BakeMesh& mesh, const BakeInstance& instance,
                        uint32 resolution) noexcept
        : mesh_(&mesh), instance_(&instance), reader_(mesh, instance, resolution) {
    }

    const BakeTexelTriangleReader& Reader() const noexcept {
        return reader_;
    }

    // 삼각형 위 texel 좌표 at의 점이다. 변에서 edgeInset(texel)보다 가까우면 안쪽으로 옮긴다.
    BakeTexelPoint MakePoint(uint32 triangle, const Vec2d& at, double edgeInset) const noexcept;

private:
    const BakeMesh* mesh_;
    const BakeInstance* instance_;
    BakeTexelTriangleReader reader_;
};

} // namespace rocks::ignis
