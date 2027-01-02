#pragma once

#include "PolyteVoxelSource.h"

// 칸 하나의 둘레에 있는 원본만 모아 둔다(Docs/Design/Polyte 10.3.3절). 칸마다 광선을 수십 개 쏘므로
// 광선마다 원본 전체의 나무를 내려가지 않게 한다.
namespace rocks::polyte_build {

// source는 이 객체보다 오래 살아야 한다. 할당하지 않는다.
class ROCKS_POLYTEBUILD_API VoxelSurroundings {
public:
    // center에서 세 축으로 half까지의 상자에 드는 것을 모은다.
    VoxelSurroundings(const VoxelSource& source, const Vec3d& center, double half) noexcept;

    // 상자 안에 원본이 없다. 그 안의 광선은 아무것도 맞지 않는다.
    bool IsEmpty() const noexcept {
        return count_ == 0;
    }

    // VoxelSource::Trace와 같은 자리를 찾는다. 선분은 모은 상자를 벗어나지 않아야 한다.
    VoxelSourceHit Trace(const Vec3d& origin, const Vec3d& direction) const noexcept;

private:
    // 이보다 많은 것이 모이는 큰 칸은 전체의 나무를 내려가는 편이 빠르다.
    static constexpr uint32 MaxLeaves = 64;

    struct Near {
        // 잎을 감싸는 메시 공간의 상자다.
        Vec3d low{};
        Vec3d high{};
    };

    // 한 자리의 잎을 더한다. 넘치면 거짓이다.
    bool Add(uint32 placed, const Vec3d& center, const Vec3d& half) noexcept;

    const VoxelSource& source_;
    // MaxLeaves보다 크면 모으지 않았다.
    uint32 count_ = 0;
    // 같은 자리의 잎은 이어져 있다.
    TriangleBvh::Leaf leaves_[MaxLeaves];
    Near boxes_[MaxLeaves];
    uint32 placed_[MaxLeaves] = {};
};

} // namespace rocks::polyte_build
