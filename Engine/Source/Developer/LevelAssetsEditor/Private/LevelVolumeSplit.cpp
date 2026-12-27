#include "LevelVolumeSplit.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

namespace rocks::level_detail {

namespace level_volume_split {

constexpr LogCategory LogLevelVolumeSplit{"LevelAssets"};

bool CellLess(const IntVec3& left, const IntVec3& right) noexcept {
    if (left.z != right.z) {
        return left.z < right.z;
    }

    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

// 두 볼륨의 벽돌을 한 색인에 합칠 수 있는지다. 렌더러가 조각을 받는 조건과 같다.
bool SameGrid(const VolumeLightmapData& left, const VolumeLightmapData& right) noexcept {
    return left.bounds.min == right.bounds.min && left.bounds.max == right.bounds.max &&
           left.indirectionDimensions == right.indirectionDimensions &&
           left.brickSize == right.brickSize;
}

} // namespace level_volume_split

void LevelVolumeSplit::Clear() noexcept {
    isSplit_ = false;
    coarse_.coarseCount = 0;
    coarse_.coarseIndirection.Clear();
    coarse_.fine.Clear();
    states_.Clear();
    bricks_.Clear();
    regions_.Clear();
}

void LevelVolumeSplit::SetSource(AssetId lighting, Span<const VolumeLightmapEntry> entries,
                                 Span<const uint8> baseIndirection) noexcept {
    lighting_ = lighting;
    entries_ = entries;
    baseIndirection_ = baseIndirection;
    Clear();
}

Result<void> LevelVolumeSplit::BuildRegions(AssetId level, Span<const Guid> embedded) noexcept {
    Clear();
    if (entries_.IsEmpty() || entries_[BaseEntry].levelInstance != Guid{} ||
        entries_[BaseEntry].data.indirection.IsEmpty() || entries_[BaseEntry].data.brickSize == 0) {
        return Result<void>::Success();
    }

    const VolumeLightmapData& base = entries_[BaseEntry].data;
    VolumeLightmapView view;
    view.indirectionDimensions = base.indirectionDimensions;
    view.indirection = baseIndirection_;
    view.brickSize = base.brickSize;
    view.brickDataDimensions = base.brickDataDimensions;
    if (auto listed = ListVolumeLightmapBricks(view, coarse_); !listed) {
        if (listed.Error() == ErrorCode::CorruptData) {
            Log::Error(level_volume_split::LogLevelVolumeSplit,
                       "Level {Level} volumetric lightmap in lighting data {Lighting} is damaged: "
                       "its indirection does not match its bricks; bake the lighting again",
                       level.value, lighting_.value);
        }

        return listed;
    }

    if (auto taken = TakeEntries(level, embedded); !taken) {
        return taken;
    }

    if (auto added = AddBricks(); !added) {
        return added;
    }

    isSplit_ = true;
    return MakeRegions();
}

Result<void> LevelVolumeSplit::TakeEntries(AssetId level, Span<const Guid> embedded) noexcept {
    HashSet<Guid> placed(states_.GetAllocator());
    for (const Guid& instance : embedded) {
        if (auto added = placed.Add(instance); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (auto sized = states_.TryResize(entries_.Size()); !sized) {
        return sized;
    }

    states_[BaseEntry] = EntryState::Placed;
    for (usize index = BaseEntry + 1; index < entries_.Size(); ++index) {
        const VolumeLightmapEntry& entry = entries_[index];
        if (!placed.Contains(entry.levelInstance)) {
            states_[index] = EntryState::Kept;
            continue;
        }

        if (level_volume_split::SameGrid(entries_[BaseEntry].data, entry.data)) {
            states_[index] = EntryState::Placed;
            continue;
        }

        states_[index] = EntryState::Dropped;
        Log::Warning(level_volume_split::LogLevelVolumeSplit,
                     "Level {Level} volumetric lightmap of level instance {Instance} was baked "
                     "with another grid than the level; its bricks are left out (bake the "
                     "lighting again)",
                     level.value, entry.levelInstance);
    }

    return Result<void>::Success();
}

// 한 칸을 둘 이상이 가지면 항목 번호가 큰 것이 이긴다. 바탕이 처음이고 인스턴스는 levelInstance
// 순이다.
Result<void> LevelVolumeSplit::AddBricks() noexcept {
    usize count = coarse_.fine.Size();
    for (usize index = BaseEntry + 1; index < entries_.Size(); ++index) {
        count += states_[index] == EntryState::Placed
                     ? entries_[index].data.subLevelBrickPositions.Size()
                     : 0;
    }

    if (auto reserved = bricks_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const VolumeLightmapFineBrick& brick : coarse_.fine) {
        (void)bricks_.TryPushBack(LevelVolumeBrick{brick.cell, BaseEntry, brick.number});
    }

    coarse_.fine = Array<VolumeLightmapFineBrick>(coarse_.fine.GetAllocator());
    for (uint32 index = BaseEntry + 1; index < entries_.Size(); ++index) {
        if (states_[index] != EntryState::Placed) {
            continue;
        }

        const Array<IntVec3>& cells = entries_[index].data.subLevelBrickPositions;
        for (uint32 number = 0; number < cells.Size(); ++number) {
            (void)bricks_.TryPushBack(LevelVolumeBrick{cells[number], index, number});
        }
    }

    algo::Sort(bricks_.View(), [](const LevelVolumeBrick& left,
                                  const LevelVolumeBrick& right) noexcept {
        if (left.cell != right.cell) {
            return level_volume_split::CellLess(left.cell, right.cell);
        }

        return left.entry != right.entry ? left.entry < right.entry : left.number < right.number;
    });
    usize kept = 0;
    for (usize index = 0; index < bricks_.Size(); ++index) {
        if (index + 1 < bricks_.Size() && bricks_[index + 1].cell == bricks_[index].cell) {
            continue;
        }

        bricks_[kept] = bricks_[index];
        ++kept;
    }

    return bricks_.TryResize(kept);
}

// 벽돌의 중심점으로 셀을 고른다. 점이라 늘 주 격자의 가장 작은 셀에 든다.
Result<void> LevelVolumeSplit::MakeRegions() noexcept {
    if (auto reserved = regions_.TryReserve(bricks_.Size()); !reserved) {
        return reserved;
    }

    const VolumeLightmapData& base = entries_[BaseEntry].data;
    const Vec3d size = base.bounds.max - base.bounds.min;
    const Vec3d cellSize(size.x / base.indirectionDimensions.x,
                         size.y / base.indirectionDimensions.y,
                         size.z / base.indirectionDimensions.z);
    const auto pointAt = [&](double x, double y, double z) noexcept {
        return base.bounds.min + Vec3d(x * cellSize.x, y * cellSize.y, z * cellSize.z);
    };
    for (const LevelVolumeBrick& brick : bricks_) {
        const Vec3d center = pointAt(brick.cell.x + 0.5, brick.cell.y + 0.5, brick.cell.z + 0.5);
        StreamingRegion region;
        region.placement = Box<double>(center, center);
        region.content =
            Box<double>(pointAt(brick.cell.x, brick.cell.y, brick.cell.z),
                        pointAt(brick.cell.x + 1.0, brick.cell.y + 1.0, brick.cell.z + 1.0));
        (void)regions_.TryPushBack(region);
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
