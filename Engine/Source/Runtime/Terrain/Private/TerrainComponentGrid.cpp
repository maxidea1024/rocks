// component 묶음의 칸 색인(Docs/Design/Terrain 4.4절 TN1f 세부).
#include <Base/NumericLimits.h>
#include <Terrain/TerrainComponentGrid.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

// 행 우선(y 먼저, 그다음 x) 순서다.
bool GridRowMajorLess(IntVec2 left, IntVec2 right) noexcept {
    if (left.y != right.y) {
        return left.y < right.y;
    }

    return left.x < right.x;
}

} // namespace

Result<TerrainComponentGrid>
TerrainComponentGrid::Create(int32 componentSizeQuads, Span<const IntVec2> sectionBases) noexcept {
    using CreateResult = Result<TerrainComponentGrid>;
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return CreateResult::Failure(ErrorCode::InvalidArgument);
    }

    constexpr int64 Int32Max = NumericLimits<int32>::Max();
    for (const IntVec2 base : sectionBases) {
        if (base.x % componentSizeQuads != 0 || base.y % componentSizeQuads != 0 ||
            static_cast<int64>(base.x) + componentSizeQuads > Int32Max ||
            static_cast<int64>(base.y) + componentSizeQuads > Int32Max) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    TerrainComponentGrid grid;
    grid.componentSizeQuads_ = componentSizeQuads;
    if (auto appended = grid.sectionBases_.TryAppend(sectionBases); !appended) {
        return CreateResult::Failure(appended.Error());
    }

    if (auto resized = grid.sorted_.TryResize(sectionBases.Size()); !resized) {
        return CreateResult::Failure(resized.Error());
    }

    for (usize index = 0; index < sectionBases.Size(); ++index) {
        grid.sorted_[index] = static_cast<int32>(index);
    }

    grid.sorted_.Sort([sectionBases](int32 left, int32 right) noexcept {
        return GridRowMajorLess(sectionBases[static_cast<usize>(left)],
                                sectionBases[static_cast<usize>(right)]);
    });

    for (usize index = 1; index < grid.sorted_.Size(); ++index) {
        if (sectionBases[static_cast<usize>(grid.sorted_[index - 1])] ==
            sectionBases[static_cast<usize>(grid.sorted_[index])]) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    return CreateResult::Success(Move(grid));
}

int32 TerrainComponentGrid::Find(int64 cellX, int64 cellY) const noexcept {
    const int64 baseX = cellX * componentSizeQuads_;
    const int64 baseY = cellY * componentSizeQuads_;
    usize low = 0;
    usize high = sorted_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const IntVec2 base = sectionBases_[static_cast<usize>(sorted_[middle])];
        const bool less = base.y != baseY ? base.y < baseY : base.x < baseX;
        if (less) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < sorted_.Size()) {
        const IntVec2 base = sectionBases_[static_cast<usize>(sorted_[low])];
        if (base.x == baseX && base.y == baseY) {
            return sorted_[low];
        }
    }

    return -1;
}

} // namespace rocks
