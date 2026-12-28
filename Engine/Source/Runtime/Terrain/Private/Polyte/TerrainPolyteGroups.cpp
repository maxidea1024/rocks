// proxy의 component를 Polyte 묶음으로 나누기(Docs/Design/Terrain 16.3절).
#include <Terrain/Polyte/TerrainPolyteGroups.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Terrain/TerrainComponentGrid.h>

namespace rocks {

Result<TerrainPolyteGroups> TerrainPolyteGroups::Create(int32 componentSizeQuads,
                                                        Span<const IntVec2> sectionBases) noexcept {
    using CreateResult = Result<TerrainPolyteGroups>;
    // 입력 검사와 행 우선 순서는 칸 색인의 규칙이다.
    auto grid = TerrainComponentGrid::Create(componentSizeQuads, sectionBases);
    if (!grid) {
        return CreateResult::Failure(grid.Error());
    }

    // 묶음의 칸과, 묶음 안의 순서(전체의 행 우선 순서)다.
    struct Placed {
        IntVec2 cell{};
        int32 component = 0;
        usize order = 0;
    };

    const int32 side = Side(componentSizeQuads);
    const Span<const int32> rows = grid.Value().RowMajorOrder();
    Array<Placed> placed(TerrainAllocator());
    if (auto reserved = placed.TryReserve(rows.Size()); !reserved) {
        return CreateResult::Failure(reserved.Error());
    }

    for (usize order = 0; order < rows.Size(); ++order) {
        const IntVec2 base = sectionBases[static_cast<usize>(rows[order])];
        const IntVec2 cell(base.x / componentSizeQuads, base.y / componentSizeQuads);
        if (!IsPlaceable(cell, componentSizeQuads)) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }

        (void)placed.TryPushBack(Placed{GroupCell(cell, side), rows[order], order});
    }

    algo::Sort(placed.View(), [](const Placed& left, const Placed& right) noexcept {
        if (left.cell.y != right.cell.y) {
            return left.cell.y < right.cell.y;
        }

        return left.cell.x != right.cell.x ? left.cell.x < right.cell.x : left.order < right.order;
    });

    TerrainPolyteGroups groups;
    if (auto reserved = groups.order_.TryReserve(placed.Size()); !reserved) {
        return CreateResult::Failure(reserved.Error());
    }

    for (const Placed& item : placed) {
        if (groups.ranges_.IsEmpty() ||
            !(groups.ranges_[groups.ranges_.Size() - 1].cell == item.cell)) {
            if (auto added = groups.ranges_.TryPushBack(Range{item.cell, groups.order_.Size(), 0});
                !added) {
                return CreateResult::Failure(added.Error());
            }
        }

        ++groups.ranges_[groups.ranges_.Size() - 1].count;
        (void)groups.order_.TryPushBack(item.component);
    }

    return CreateResult::Success(Move(groups));
}

} // namespace rocks
