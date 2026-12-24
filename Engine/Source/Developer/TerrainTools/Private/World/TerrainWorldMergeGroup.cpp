// World 병합의 LOD 그룹 이웃 몫: 법선 격자 채우기, 이웃 줄 저장, 이웃의 병합 예약
// (Docs/Design/Terrain 9.3.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainGroupHeights.h"
#include "TerrainWorldMergeState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Edit/TerrainNeighborEdges.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 정점 (x, y)가 자기 지형에 없으면 격자에 높이를 넣는다(격자 밖이면 버린다).
void TerrainWorldMergePutGroupVertex(IntVec2 vertex, uint16 height, IntVec2 origin, int32 side,
                                     Span<uint16> heights, Span<uint8> valid) noexcept {
    const int32 x = vertex.x - origin.x;
    const int32 y = vertex.y - origin.y;
    if (x < 0 || y < 0 || x >= side || y >= side) {
        return;
    }

    const usize at = static_cast<usize>(y) * static_cast<usize>(side) + static_cast<usize>(x);
    if (valid[at] == 0) {
        heights[at] = height;
        valid[at] = 1;
    }
}

// cellKey 칸에 있는 이웃의 높이로 격자를 채운다.
void TerrainWorldMergeFillCell(TerrainWorldMergeState& state, const TerrainGroupCell& cell,
                               IntVec2 cellKey, IntVec2 origin, int32 side, Span<uint16> heights,
                               Span<uint8> valid) noexcept {
    const int32 quads = state.info.ComponentSizeQuads();
    const usize row = static_cast<usize>(quads) + 1;
    const IntVec2 base{cellKey.x * quads, cellKey.y * quads};
    const int32 minX = math::Max(origin.x, base.x);
    const int32 minY = math::Max(origin.y, base.y);
    const int32 maxX = math::Min(origin.x + side - 1, base.x + quads);
    const int32 maxY = math::Min(origin.y + side - 1, base.y + quads);
    const bool read = TerrainGroupReadHeights(
        state.world, cell.component, row * row, [&](Span<const uint16> source) noexcept {
            for (int32 y = minY; y <= maxY; ++y) {
                for (int32 x = minX; x <= maxX; ++x) {
                    const usize from =
                        static_cast<usize>(y - base.y) * row + static_cast<usize>(x - base.x);
                    TerrainWorldMergePutGroupVertex(IntVec2{x, y}, source[from], origin, side,
                                                    heights, valid);
                }
            }
        });
    if (!read) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} border normals ignore terrain {Neighbor} at grid key ({X}, "
                     "{Y}): its merged heights could not be read",
                     state.info.TerrainGuid(), cell.terrainGuid, cell.key.x, cell.key.y);
    }
}

// key 칸 component에 저장된 줄로 격자를 채운다. 그 방향에 지금 아무 component도 없을 때만 쓴다.
void TerrainWorldMergeFillRows(const TerrainWorldMergeState& state, usize index, IntVec2 key,
                               IntVec2 origin, int32 side, Span<uint16> heights,
                               Span<uint8> valid) noexcept {
    const int32 quads = state.info.ComponentSizeQuads();
    const TerrainNeighborEdges& edges = state.edit.EditData(index).neighborEdges;
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const Array<uint16>& row = edges.directions[direction].heights;
        const IntVec2 target = key + TerrainComponentKeys::Neighbors[direction];
        if (row.IsEmpty() || !state.info.FindComponent(target).IsNull() ||
            state.group.FindCell(target).HasValue()) {
            continue;
        }

        for (usize vertex = 0; vertex < row.Size(); ++vertex) {
            const IntVec2 outside = TerrainGroupNeighbors::OutsideVertex(direction, quads, vertex);
            TerrainWorldMergePutGroupVertex(
                IntVec2{key.x * quads + outside.x, key.y * quads + outside.y}, row[vertex], origin,
                side, heights, valid);
        }
    }
}

// index번 component의 줄 하나를 지금 이웃에 맞춘다(9.3.1절 "저장하는 줄").
Result<void> TerrainWorldMergeStoreRow(TerrainWorldMergeState& state, usize index,
                                       usize direction) noexcept {
    const int32 quads = state.info.ComponentSizeQuads();
    const IntVec2 target =
        state.edit.ComponentKey(index) + TerrainComponentKeys::Neighbors[direction];
    Array<uint16>& row = state.edit.EditData(index).neighborEdges.directions[direction].heights;
    if (!state.group.InGroup() || !state.info.FindComponent(target).IsNull()) {
        row.Clear();
        return Result<void>::Success();
    }

    const Optional<TerrainGroupCell> cell = state.group.FindCell(target);
    if (!cell.HasValue()) {
        // 이웃의 레벨이 내려가 있을 수 있다. 없어진 이웃의 줄은 감시자가 비운다.
        return Result<void>::Success();
    }

    const usize side = static_cast<usize>(quads) + 1;
    Array<uint16> copied(TerrainAllocator());
    Result<void> stored = Result<void>::Success();
    const bool read = TerrainGroupReadHeights(
        state.world, cell->component, side * side, [&](Span<const uint16> heights) noexcept {
            stored = TerrainGroupNeighbors::CopyRow(heights, quads, direction, copied);
        });
    if (!stored) {
        return stored;
    }

    if (read) {
        row = Move(copied);
    }

    return Result<void>::Success();
}

// cell의 component가 우리 쪽(direction의 반대)으로 저장한 줄이 index번 component의 새 높이와
// 다르면 그 병합을 예약한다. 예약했으면 참이다.
bool TerrainWorldMergeRequestCell(TerrainWorldMergeState& state, usize index, usize direction,
                                  const TerrainGroupCell& cell) noexcept {
    const usize toward = TerrainGroupNeighbors::Opposite(direction);
    const TerrainInfo* other = state.subsystem.FindInfo(cell.terrainGuid);
    // 이웃이 이 자리에 자기 component도 가지면 우리 높이를 읽지 않는다.
    if (other == nullptr ||
        !other->FindComponent(cell.key + TerrainComponentKeys::Neighbors[toward]).IsNull()) {
        return false;
    }

    const int32 quads = state.info.ComponentSizeQuads();
    const Span<const uint16> heights = state.edit.EditData(index).merged.heights.View();
    ObjectHandle proxy;
    auto stale = state.world.With<TerrainComponent>(
        cell.component, [&](TerrainComponent& component) noexcept {
            const TerrainComponentEditData* data = component.EditData();
            proxy = component.GetOwner();
            return data != nullptr && !TerrainGroupNeighbors::RowMatches(
                                          heights, quads, toward,
                                          data->neighborEdges.directions[toward].heights.View());
        });
    if (!stale || !stale.Value()) {
        return false;
    }

    auto requested =
        state.subsystem.RequestMerge(cell.terrainGuid, cell.component, TerrainMergeKind::Heightmap);
    if (requested) {
        requested = state.subsystem.NoteProxyModified(cell.terrainGuid, proxy);
    }

    if (!requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} component at grid key ({X}, {Y}) could not be asked to "
                   "follow the edge of terrain {Neighbor}: {Error}",
                   cell.terrainGuid, cell.key.x, cell.key.y, state.info.TerrainGuid(),
                   ErrorCodeName(requested.Error()));
        state.Fail(requested.Error());
        return false;
    }

    return true;
}

} // namespace

void TerrainWorldMergeFillGroup(TerrainWorldMergeState& state, IntVec2 key, IntVec2 origin,
                                int32 side, Span<uint16> heights, Span<uint8> valid) noexcept {
    if (!state.group.InGroup()) {
        return;
    }

    // 지금 있는 이웃이 저장된 줄보다 앞선다.
    for (int32 cy = key.y - 1; cy <= key.y + 1; ++cy) {
        for (int32 cx = key.x - 1; cx <= key.x + 1; ++cx) {
            const IntVec2 cellKey{cx, cy};
            if (!state.info.FindComponent(cellKey).IsNull()) {
                continue;
            }

            if (const Optional<TerrainGroupCell> cell = state.group.FindCell(cellKey);
                cell.HasValue()) {
                TerrainWorldMergeFillCell(state, *cell, cellKey, origin, side, heights, valid);
            }
        }
    }

    for (int32 cy = key.y - 1; cy <= key.y + 1; ++cy) {
        for (int32 cx = key.x - 1; cx <= key.x + 1; ++cx) {
            const usize index = TerrainWorldMergeIndexAt(state, IntVec2{cx, cy});
            if (index != state.entries.Size()) {
                TerrainWorldMergeFillRows(state, index, IntVec2{cx, cy}, origin, side, heights,
                                          valid);
            }
        }
    }
}

void TerrainWorldMergeGroupRows(TerrainWorldMergeState& state) noexcept {
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!entry.heightsMerged || entry.heightsFailed) {
            continue;
        }

        for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
            if (auto stored = TerrainWorldMergeStoreRow(state, index, direction); !stored) {
                TerrainWorldMergeLogFailure(state, index, "neighbor edges", stored.Error());
                state.Fail(stored.Error());
                entry.heightsFailed = true;
                break;
            }
        }
    }
}

void TerrainWorldMergeGroupRequests(TerrainWorldMergeState& state) noexcept {
    if (state.group.Terrains().IsEmpty()) {
        return;
    }

    for (usize index = 0; index < state.entries.Size(); ++index) {
        if (!state.entries[index].heightsMerged) {
            continue;
        }

        for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
            const IntVec2 target =
                state.edit.ComponentKey(index) + TerrainComponentKeys::Neighbors[direction];
            if (!state.info.FindComponent(target).IsNull()) {
                continue;
            }

            const Optional<TerrainGroupCell> cell = state.group.FindCell(target);
            if (cell.HasValue() && TerrainWorldMergeRequestCell(state, index, direction, *cell)) {
                ++state.outcome.groupNeighbors;
            }
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
