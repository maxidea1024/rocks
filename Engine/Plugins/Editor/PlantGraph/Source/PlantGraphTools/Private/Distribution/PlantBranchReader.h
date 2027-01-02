#pragma once

#include "PlantBranchLengths.h"
#include "PlantBranchSpot.h"

// 가지를 따라 아무 자리의 값을 읽는다(Docs/Design/Foliage 17.13절).
namespace rocks::plant {

// 가지 하나를 읽는다. 점이 둘 이상이고 길이가 0보다 큰 가지여야 한다.
class PlantBranchReader {
public:
    PlantBranchReader(const PlantSiteSource& source, const PlantBranchLengths& lengths,
                      uint32 branch) noexcept;

    usize PointCount() const noexcept {
        return points_.Size();
    }

    // 가지의 at번째 점까지의 길이다.
    float Along(usize at) const noexcept {
        return at == 0 ? 0.0f : lengths_.along[points_[at]];
    }

    // 가지의 at번째 점의 값이다. 줄기가 아닌 가지의 첫 점은 방향과 세대를 둘째 점에서 얻는다.
    PlantBranchSpot PointAt(usize at) const noexcept;

    // 밑동에서 distance만큼 간 자리의 값이다.
    PlantBranchSpot SpotAt(float distance) const noexcept;

    // 마디의 방향이다. 길이가 0인 마디면 0이다.
    Vec3 DirectionOf(usize segment) const noexcept;

private:
    PlantBudFrame GrownFrameAt(usize at) const noexcept;

    const PlantSiteSource& source_;
    const PlantBranchLengths& lengths_;
    const PlantBranch& branch_;
    Span<const uint32> points_;
    float baseRadius_;
};

// vector에서 단위 벡터 axis에 나란한 성분을 뺀 방향이다. 나란하면 axis에 수직인 아무 방향이다.
Vec3 PerpendicularTo(const Vec3& axis, const Vec3& vector) noexcept;

} // namespace rocks::plant
