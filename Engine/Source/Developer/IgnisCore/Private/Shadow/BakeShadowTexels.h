#pragma once

#include <Core/Containers/Array.h>

#include "BakeShadowContext.h"

namespace rocks::ignis {

// 할당의 texel마다 하나씩인 저해상도 그림자 점이다(Docs/Design/Ignis 14.11.7절 1단계). 광원과
// 관계없으므로 할당마다 한 번 만든다.
class BakeShadowTexels {
public:
    explicit BakeShadowTexels(Allocator& allocator) noexcept
        : points_(allocator), flags_(allocator), openPoints_(allocator) {
    }

    // needsOpenPoints면 라이트맵 표본점마다 묻혔는지도 남긴다(면적 그림자가 쓴다).
    ErrorCode Build(const BakeShadowContext& context, bool needsOpenPoints) noexcept;

    bool HasPoint(usize texel) const noexcept {
        return (flags_[texel] & HasPointFlag) != 0;
    }

    bool IsTwoSided(usize texel) const noexcept {
        return (flags_[texel] & TwoSidedFlag) != 0;
    }

    const BakeShadowPoint& PointAt(usize texel) const noexcept {
        return points_[texel];
    }

    // 점이 있는 texel의 수다. 광원이 비추는지와 관계없다(3단계의 N0).
    usize PointCount() const noexcept {
        return pointCount_;
    }

    // 라이트맵 표본점(BakeTexelPoints::PointsOf) 가운데 쓸 점의 bit다.
    uint32 OpenPointsOf(usize texel) const noexcept {
        return openPoints_[texel];
    }

private:
    static constexpr uint8 HasPointFlag = 1;
    static constexpr uint8 TwoSidedFlag = 2;

    ErrorCode BuildTile(const BakeShadowContext& context, const BakeTexelRect& tile,
                        bool needsOpenPoints) noexcept;

    Array<BakeShadowPoint> points_;
    Array<uint8> flags_;
    Array<uint8> openPoints_;
    usize pointCount_ = 0;
};

} // namespace rocks::ignis
