#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

#include "PolyteVoxelCell.h"

// 묶음을 줄이며 뺀 칸이다(Docs/Design/Polyte 10.3.4절 3). 다음 단계가 칸을 찾을 때만 쓰고 결과에는
// 남지 않는다. 칸의 크기는 그 cluster의 voxel 크기다.
namespace rocks::polyte_build {

class DroppedVoxels {
public:
    explicit DroppedVoxels(Allocator& allocator) noexcept : cells_(allocator), ranges_(allocator) {
    }

    // 적지 않은 cluster는 비어 있다.
    Span<const VoxelCell> Of(uint32 cluster) const noexcept {
        return cluster < ranges_.Size()
                   ? cells_.View().Slice(ranges_[cluster].first, ranges_[cluster].count)
                   : Span<const VoxelCell>();
    }

    // cluster 하나의 칸을 적는다. 번호가 커지는 차례로 부른다. 오류: 할당 실패.
    Result<void> Set(uint32 cluster, Span<const VoxelCell> cells) noexcept {
        if (auto grown = ranges_.TryResize(usize{cluster} + 1); !grown) {
            return grown;
        }

        ranges_[cluster] =
            Range{static_cast<uint32>(cells_.Size()), static_cast<uint32>(cells.Size())};
        return cells_.TryAppend(cells);
    }

private:
    struct Range {
        uint32 first = 0;
        uint32 count = 0;
    };

    Array<VoxelCell> cells_;
    Array<Range> ranges_;
};

} // namespace rocks::polyte_build
