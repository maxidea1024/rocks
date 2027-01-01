#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <WorldStreaming/StreamingCellIndex.h>

namespace rocks {

namespace {

constexpr LogCategory LogStreamingCellIndex{"WorldStreaming"};
// double이 빠짐없이 담는 정수의 끝이다(2^53). 칸 번호는 이 안으로 자른다.
constexpr double MaxExactTile = 9007199254740992.0;
// 셀 하나를 적는 칸 수의 상한이다. 쿠킹이 나눈 셀은 축마다 칸 셋을 넘지 않는다(3.3절).
constexpr double MaxTilesPerCell = 27.0;

int64 TileCoordinate(double position, double origin, double size) noexcept {
    const double tile = math::Floor((position - origin) / size);
    return static_cast<int64>(math::Clamp(tile, -MaxExactTile, MaxExactTile));
}

double TileSpan(int64 low, int64 high) noexcept {
    return static_cast<double>(high) - static_cast<double>(low) + 1.0;
}

Result<void> Reject(const StreamingCellInfo& cell, const char* reason) noexcept {
    Log::Error(LogStreamingCellIndex,
               "Streaming cell {Cell} does not fit the map settings: {Reason}", cell.name.View(),
               reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// HLOD 셀 number의 소스 표가 틀린 까닭이다. 없으면 null이다.
const char* FindSourceFault(const StreamingCellInfo& cell, uint32 number) noexcept {
    if (cell.hlodSources.IsEmpty() == cell.hlod) {
        return cell.hlod ? "the HLOD cell stands in for no cell"
                         : "only HLOD cells stand in for other cells";
    }

    for (usize index = 0; index < cell.hlodSources.Size(); ++index) {
        const HlodCellSource& source = cell.hlodSources[index];
        if (source.sourceCell >= number) {
            return "an HLOD source is not an earlier cell";
        }

        if (index > 0 && !GuidLess(cell.hlodSources[index - 1].actor, source.actor)) {
            return "the HLOD sources are not in order";
        }
    }

    return nullptr;
}

const char* FindFault(const StreamingCellInfo& cell, uint32 number,
                      const WorldStreamingSettings& settings, usize gridCount) noexcept {
    if (cell.grid >= gridCount) {
        return "the grid does not exist";
    }

    if (cell.hlod != (cell.grid >= settings.GridCount())) {
        return "the grid does not match the kind of the cell";
    }

    if (const char* fault = FindSourceFault(cell, number); fault != nullptr) {
        return fault;
    }

    for (usize index = 0; index < cell.layers.Size(); ++index) {
        if (cell.layers[index] >= settings.layers.Size() ||
            (index > 0 && cell.layers[index - 1] >= cell.layers[index])) {
            return "the layers are not a sorted list of map layers";
        }
    }

    if (!cell.contentBounds.IsValid() || !cell.cellBounds.IsValid()) {
        return "the bounds are not valid";
    }

    const bool levelFits = cell.spatial ? cell.hierarchyLevel <= MaxStreamingCellLevel
                                        : cell.hierarchyLevel == NonSpatialHierarchyLevel;
    return levelFits ? nullptr : "the hierarchy level is out of range";
}

Result<void> CheckHlodGrids(Span<const StreamingGrid> grids) noexcept {
    for (const StreamingGrid& grid : grids) {
        const bool finite = math::IsFinite(grid.origin.x) && math::IsFinite(grid.origin.y) &&
                            math::IsFinite(grid.origin.z);
        if (grid.name.IsNone() || grid.cellSize < 1 || grid.loadingRange < 1 || !finite) {
            Log::Error(LogStreamingCellIndex, "An HLOD streaming grid is not valid");
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

} // namespace

StreamingCellIndex::StreamingCellIndex(Allocator& allocator) noexcept
    : grids_(allocator), cells_(allocator), nonSpatial_(allocator), slots_(allocator),
      entries_(allocator), levels_(allocator) {
}

void StreamingCellIndex::Clear() noexcept {
    grids_.Clear();
    cells_.Clear();
    nonSpatial_.Clear();
    slots_.Clear();
    entries_.Clear();
    levels_.Clear();
}

Result<void> StreamingCellIndex::Build(const WorldStreamingSettings& settings, Name mainGridName,
                                       Array<StreamingCellInfo> cells,
                                       Span<const StreamingGrid> hlodGrids) noexcept {
    Clear();
    cells_ = Move(cells);
    auto built = CheckHlodGrids(hlodGrids);
    if (built) {
        built = Check(settings, settings.GridCount() + hlodGrids.Size());
    }

    for (uint32 index = 0; built && index < settings.GridCount(); ++index) {
        built = grids_.TryPushBack(settings.Grid(index));
    }

    if (built) {
        built = grids_.TryAppend(hlodGrids);
    }

    if (built) {
        grids_[0].name = mainGridName;
        built = BuildLevels();
    }

    if (!built) {
        Clear();
    }

    return built;
}

Result<void> StreamingCellIndex::Check(const WorldStreamingSettings& settings,
                                       usize gridCount) const noexcept {
    for (uint32 number = 0; number < cells_.Size(); ++number) {
        const StreamingCellInfo& cell = cells_[number];
        if (const char* fault = FindFault(cell, number, settings, gridCount); fault != nullptr) {
            return Reject(cell, fault);
        }
    }

    return CheckNames();
}

Result<void> StreamingCellIndex::CheckNames() const noexcept {
    Array<uint32> order(cells_.GetAllocator());
    if (auto reserved = order.TryReserve(cells_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < cells_.Size(); ++index) {
        (void)order.TryPushBack(index);
    }

    order.Sort([this](uint32 left, uint32 right) noexcept {
        return StringView::CompareBytes(cells_[left].name.View(), cells_[right].name.View()) < 0;
    });
    for (usize index = 1; index < order.Size(); ++index) {
        if (cells_[order[index - 1]].name.View() == cells_[order[index]].name.View()) {
            return Reject(cells_[order[index]], "another cell has the same name");
        }
    }

    return Result<void>::Success();
}

StreamingCellIndex::Tile StreamingCellIndex::TileAt(const Level& level,
                                                    const Vec3d& position) noexcept {
    return {TileCoordinate(position.x, level.origin.x, level.tileSize),
            TileCoordinate(position.y, level.origin.y, level.tileSize),
            TileCoordinate(position.z, level.origin.z, level.tileSize)};
}

bool StreamingCellIndex::EntryLess(const Entry& left, const Entry& right) noexcept {
    if (left.tile.z != right.tile.z) {
        return left.tile.z < right.tile.z;
    }

    if (left.tile.y != right.tile.y) {
        return left.tile.y < right.tile.y;
    }

    return left.tile.x != right.tile.x ? left.tile.x < right.tile.x : left.slot < right.slot;
}

Result<void> StreamingCellIndex::BuildLevels() noexcept {
    for (uint32 index = 0; index < cells_.Size(); ++index) {
        Slot slot;
        slot.cell = index;
        auto added =
            cells_[index].spatial ? slots_.TryPushBack(slot) : nonSpatial_.TryPushBack(index);
        if (!added) {
            return added;
        }
    }

    slots_.Sort([this](const Slot& left, const Slot& right) noexcept {
        const StreamingCellInfo& a = cells_[left.cell];
        const StreamingCellInfo& b = cells_[right.cell];
        if (a.grid != b.grid) {
            return a.grid < b.grid;
        }

        return a.hierarchyLevel != b.hierarchyLevel ? a.hierarchyLevel < b.hierarchyLevel
                                                    : left.cell < right.cell;
    });
    for (uint32 first = 0; first < slots_.Size();) {
        const StreamingCellInfo& cell = cells_[slots_[first].cell];
        const StreamingGrid& grid = grids_[cell.grid];
        Level level;
        level.grid = cell.grid;
        level.tileSize = static_cast<double>(math::Max(grid.cellSize, 1)) *
                         static_cast<double>(uint64{1} << cell.hierarchyLevel);
        level.origin = grid.origin;
        level.firstSlot = first;
        while (first < slots_.Size() && cells_[slots_[first].cell].grid == cell.grid &&
               cells_[slots_[first].cell].hierarchyLevel == cell.hierarchyLevel) {
            ++first;
        }

        level.slotCount = first - level.firstSlot;
        if (auto added = AddEntries(level); !added) {
            return added;
        }

        if (auto added = levels_.TryPushBack(level); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingCellIndex::AddEntries(Level& level) noexcept {
    level.firstEntry = static_cast<uint32>(entries_.Size());
    for (uint32 index = level.firstSlot; index < level.firstSlot + level.slotCount; ++index) {
        Slot& slot = slots_[index];
        const Box<double>& bounds = cells_[slot.cell].contentBounds;
        slot.min = TileAt(level, bounds.min);
        slot.max = TileAt(level, bounds.max);
        if (grids_[level.grid].is2D) {
            slot.min.z = 0;
            slot.max.z = 0;
        }

        slot.wide = TileSpan(slot.min.x, slot.max.x) * TileSpan(slot.min.y, slot.max.y) *
                        TileSpan(slot.min.z, slot.max.z) >
                    MaxTilesPerCell;
        if (slot.wide) {
            ++level.wideCount;
            continue;
        }

        const bool first = entries_.Size() == level.firstEntry;
        level.min =
            first ? slot.min
                  : Tile{math::Min(level.min.x, slot.min.x), math::Min(level.min.y, slot.min.y),
                         math::Min(level.min.z, slot.min.z)};
        level.max =
            first ? slot.max
                  : Tile{math::Max(level.max.x, slot.max.x), math::Max(level.max.y, slot.max.y),
                         math::Max(level.max.z, slot.max.z)};
        for (int64 z = slot.min.z; z <= slot.max.z; ++z) {
            for (int64 y = slot.min.y; y <= slot.max.y; ++y) {
                for (int64 x = slot.min.x; x <= slot.max.x; ++x) {
                    if (auto added = entries_.TryPushBack(Entry{{x, y, z}, index}); !added) {
                        return added;
                    }
                }
            }
        }
    }

    level.entryCount = static_cast<uint32>(entries_.Size()) - level.firstEntry;
    algo::Sort(entries_.View().Slice(level.firstEntry, level.entryCount), &EntryLess);
    return Result<void>::Success();
}

Result<void> StreamingCellIndex::AddIfHit(uint32 slot, const StreamingVolume& volume,
                                          Array<uint32>& out) const noexcept {
    const uint32 cell = slots_[slot].cell;
    return IntersectsStreamingVolume(volume, cells_[cell].contentBounds) ? out.TryPushBack(cell)
                                                                         : Result<void>::Success();
}

Result<void> StreamingCellIndex::ScanSlots(const Level& level, const StreamingVolume& volume,
                                           bool wideOnly, Array<uint32>& out) const noexcept {
    for (uint32 slot = level.firstSlot; slot < level.firstSlot + level.slotCount; ++slot) {
        if (wideOnly && !slots_[slot].wide) {
            continue;
        }

        if (auto added = AddIfHit(slot, volume, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingCellIndex::VisitTiles(const Level& level, const Tile& low, const Tile& high,
                                            const StreamingVolume& volume,
                                            Array<uint32>& out) const noexcept {
    const Span<const Entry> entries = entries_.View().Slice(level.firstEntry, level.entryCount);
    for (int64 z = low.z; z <= high.z; ++z) {
        for (int64 y = low.y; y <= high.y; ++y) {
            const Entry start{{low.x, y, z}, 0};
            for (usize at = algo::LowerBound(entries, start, &EntryLess);
                 at < entries.Size() && entries[at].tile.z == z && entries[at].tile.y == y &&
                 entries[at].tile.x <= high.x;
                 ++at) {
                // 여러 칸에 적힌 셀은 물음과 겹치는 첫 칸에서만 본다.
                const Tile& tile = entries[at].tile;
                const Slot& slot = slots_[entries[at].slot];
                if (tile.x != math::Max(slot.min.x, low.x) ||
                    tile.y != math::Max(slot.min.y, low.y) ||
                    tile.z != math::Max(slot.min.z, low.z)) {
                    continue;
                }

                if (auto added = AddIfHit(entries[at].slot, volume, out); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingCellIndex::FindCells(uint32 grid, const StreamingVolume& volume,
                                           Array<uint32>& out) const noexcept {
    const Vec3d reach(volume.radius, volume.radius, volume.radius);
    for (const Level& level : levels_) {
        if (level.grid != grid) {
            continue;
        }

        Tile low = TileAt(level, volume.center - reach);
        Tile high = TileAt(level, volume.center + reach);
        if (volume.ignoresHeight || grids_[grid].is2D) {
            low.z = level.min.z;
            high.z = level.max.z;
        }

        low = Tile{math::Max(low.x, level.min.x), math::Max(low.y, level.min.y),
                   math::Max(low.z, level.min.z)};
        high = Tile{math::Min(high.x, level.max.x), math::Min(high.y, level.max.y),
                    math::Min(high.z, level.max.z)};
        const bool empty =
            level.entryCount == 0 || low.x > high.x || low.y > high.y || low.z > high.z;
        // 볼 줄이 셀보다 많으면 셀을 모두 훑는 쪽이 싸다.
        const bool scan = !empty && TileSpan(low.y, high.y) * TileSpan(low.z, high.z) >=
                                        static_cast<double>(level.slotCount);
        if (scan || level.wideCount != 0) {
            if (auto added = ScanSlots(level, volume, !scan, out); !added) {
                return added;
            }
        }

        if (!empty && !scan) {
            if (auto added = VisitTiles(level, low, high, volume, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StreamingCellIndex::FindCellsUnder(const Vec3d& place,
                                                Array<uint32>& out) const noexcept {
    constexpr uint32 MainGrid = 0;
    if (grids_.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize first = out.Size();
    StreamingVolume point;
    point.center = place;
    if (auto found = FindCells(MainGrid, point, out); !found) {
        (void)out.TryRemoveAt(first, out.Size() - first);
        return found;
    }

    if (grids_[MainGrid].is2D) {
        return Result<void>::Success();
    }

    usize kept = first;
    for (usize at = first; at < out.Size(); ++at) {
        const Box<double>& content = cells_[out[at]].contentBounds;
        if (content.min.z <= place.z && place.z - content.max.z <= MaxHeightAboveCell) {
            out[kept++] = out[at];
        }
    }

    (void)out.TryRemoveAt(kept, out.Size() - kept);
    return Result<void>::Success();
}

} // namespace rocks
