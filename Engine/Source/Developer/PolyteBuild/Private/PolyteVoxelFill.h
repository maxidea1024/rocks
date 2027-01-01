#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

#include "PolytePlacement.h"
#include "PolyteVoxelCell.h"

// 삼각형과 더 작은 voxel이 지나는 칸을 찾는다(Docs/Design/Polyte 10.3.2절).
namespace rocks::polyte_build {

// 칸을 모으는 통이다. 상한을 넘으면 더 받지 않는다.
//
// 사용 예:
//   VoxelFill fill(allocator, size, maxCells);
//   if (auto added = fill.AddTriangle(a, b, c); !added) { return added; }
//   if (fill.IsFull()) { UseLargerSize(); }
//   VoxelCells cells(allocator);
//   if (auto taken = fill.TakeSorted(cells); !taken) { return taken; }
class ROCKS_POLYTEBUILD_API VoxelFill {
public:
    VoxelFill(Allocator& allocator, double size, usize maxCells) noexcept
        : cells_(allocator), size_(size), maxCells_(maxCells) {
    }

    // 상한보다 많은 칸이 필요했다. 모은 칸은 일부뿐이다.
    bool IsFull() const noexcept {
        return cells_.Count() > maxCells_;
    }

    // 삼각형이 지나는 칸이다. 칸의 아래쪽 면에 닿으면 그 칸이고 위쪽 면에 닿기만 하면 아니다.
    // 넓이가 0이면 더하지 않는다. 오류: 할당 실패.
    Result<void> AddTriangle(const Vec3& a, const Vec3& b, const Vec3& c) noexcept;

    // 크기가 childSize인 격자의 칸 하나와 겹치는 칸이다. 닿기만 한 칸은 넣지 않는다. 오류: 할당
    // 실패.
    Result<void> AddCell(const VoxelCell& cell, double childSize) noexcept;

    // 부품 공간의 격자에 있는 칸 하나를 메시 공간으로 옮긴 것이 지나는 칸이다. 옮긴 칸이 이 격자의
    // 칸보다 크지 않아야 한다(크면 속이 빌 수 있다). 오류: 할당 실패.
    Result<void> AddPlacedCell(const VoxelCell& cell, double childSize,
                               const Placement& placement) noexcept;

    // position이 든 칸이다. 오류: 할당 실패.
    Result<void> AddPoint(const Vec3& position) noexcept;

    // 모은 칸을 정렬해 out에 넣는다. 오류: 할당 실패.
    Result<void> TakeSorted(VoxelCells& out) const noexcept;

private:
    Result<void> Add(const VoxelCell& cell) noexcept;

    HashMap<VoxelCell, uint8> cells_;
    double size_ = 0.0;
    usize maxCells_ = 0;
};

} // namespace rocks::polyte_build
