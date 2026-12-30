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
        const TerrainNeighborEdge& edge = edges.directions[direction];
        const Array<uint16>& row = edge.heights;
        const IntVec2 target = key + TerrainComponentKeys::Neighbors[direction];
        if (row.IsEmpty() || !state.info.FindComponent(target).IsNull() ||
            state.group.FindCell(target).HasValue() || !state.group.KeepsRow(edge.terrainGuid)) {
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
    TerrainNeighborEdge& edge = state.edit.EditData(index).neighborEdges.directions[direction];
    if (!state.group.InGroup() || !state.info.FindComponent(target).IsNull()) {
        edge.Clear();
        return Result<void>::Success();
    }

    const Optional<TerrainGroupCell> cell = state.group.FindCell(target);
    if (!cell.HasValue()) {
        if (!state.group.KeepsRow(edge.terrainGuid)) {
            edge.Clear();
        }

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
        edge.heights = Move(copied);
        edge.terrainGuid = cell->terrainGuid;
    }

    return Result<void>::Success();
}

// 맞댈 수 있는 지형 하나에 예약을 보내는 동안의 상태다. 그 지형이 고르는 이웃은 처음 필요할 때 한
// 번만 찾는다.
struct TerrainWorldMergeGroupTarget {
    const TerrainGroupNeighbor& neighbor;
    const TerrainInfo& info;
    TerrainGroupNeighbors group{};
    bool searched = false;
    bool failed = false;
    bool requested = false;
};

// target 지형이 자기 칸 cellKey의 이웃으로 component를 고르는지다. 여러 지형이 겹치면 다른 지형을
// 고를 수 있다.
bool TerrainWorldMergeTargetReads(TerrainWorldMergeState& state,
                                  TerrainWorldMergeGroupTarget& target, IntVec2 cellKey,
                                  ObjectHandle component) noexcept {
    if (!target.searched) {
        target.searched = true;
        auto found = TerrainGroupNeighbors::Find(state.world, target.neighbor.terrainGuid);
        if (!found) {
            Log::Error(LogTerrainTools,
                       "Terrain {Neighbor} could not be asked to follow the edge of terrain "
                       "{Terrain}: its LOD group neighbors could not be found: {Error}",
                       target.neighbor.terrainGuid, state.info.TerrainGuid(),
                       ErrorCodeName(found.Error()));
            state.Fail(found.Error());
            target.failed = true;
            return false;
        }

        target.group = Move(found.Value());
    }

    const Optional<TerrainGroupCell> cell = target.group.FindCell(cellKey);
    return cell.HasValue() && cell->component == component;
}

// index번 component의 direction 쪽에 있는 target 지형의 component가 우리 쪽으로 저장한 줄이 새
// 높이와 다르면 그 병합을 예약한다.
void TerrainWorldMergeRequestCell(TerrainWorldMergeState& state, usize index, usize direction,
                                  TerrainWorldMergeGroupTarget& target) noexcept {
    const usize toward = TerrainGroupNeighbors::Opposite(direction);
    const IntVec2 otherKey = state.edit.ComponentKey(index) +
                             TerrainComponentKeys::Neighbors[direction] - target.neighbor.keyOffset;
    const IntVec2 ourKey = otherKey + TerrainComponentKeys::Neighbors[toward];
    const ObjectHandle component = target.info.FindComponent(otherKey);
    // 그 지형이 이 자리에 자기 component도 가지면 우리 높이를 읽지 않는다.
    if (component.IsNull() || !target.info.FindComponent(ourKey).IsNull()) {
        return;
    }

    const int32 quads = state.info.ComponentSizeQuads();
    const Span<const uint16> heights = state.edit.EditData(index).merged.heights.View();
    ObjectHandle proxy;
    auto stale =
        state.world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            const TerrainComponentEditData* data = value.EditData();
            proxy = value.GetOwner();
            if (data == nullptr) {
                return false;
            }

            const TerrainNeighborEdge& edge = data->neighborEdges.directions[toward];
            return edge.terrainGuid != state.info.TerrainGuid() ||
                   !TerrainGroupNeighbors::RowMatches(heights, quads, toward, edge.heights.View());
        });
    if (!stale || !stale.Value() ||
        !TerrainWorldMergeTargetReads(state, target, ourKey, state.edit.ComponentAt(index))) {
        return;
    }

    const Guid& terrainGuid = target.neighbor.terrainGuid;
    auto requested =
        state.subsystem.RequestMerge(terrainGuid, component, TerrainMergeKind::Heightmap);
    if (requested) {
        // 재저장 목록에 넣지 못해도 예약한 병합은 이번에 처리한다.
        target.requested = true;
        ++state.outcome.groupNeighbors;
        requested = state.subsystem.NoteProxyModified(terrainGuid, proxy);
    }

    if (!requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} component at grid key ({X}, {Y}) could not be asked to "
                   "follow the edge of terrain {Neighbor}: {Error}",
                   terrainGuid, otherKey.x, otherKey.y, state.info.TerrainGuid(),
                   ErrorCodeName(requested.Error()));
        state.Fail(requested.Error());
    }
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
    for (const TerrainGroupNeighbor& neighbor : state.group.Terrains()) {
        const TerrainInfo* other = state.subsystem.FindInfo(neighbor.terrainGuid);
        IntVec2 minimum{};
        IntVec2 maximum{};
        // 주인이 없는 지형은 병합할 수 없다. 주인이 로드되면 감시자가 견준다.
        if (other == nullptr || other->Owner().IsNull() ||
            !other->ComponentBounds(minimum, maximum)) {
            continue;
        }

        // 그 지형과 맞닿을 수 있는 우리 칸이다.
        minimum = minimum + neighbor.keyOffset - IntVec2{1, 1};
        maximum = maximum + neighbor.keyOffset + IntVec2{1, 1};
        TerrainWorldMergeGroupTarget target{.neighbor = neighbor, .info = *other};
        for (usize index = 0; index < state.entries.Size() && !target.failed; ++index) {
            const IntVec2 key = state.edit.ComponentKey(index);
            if (!state.entries[index].heightsMerged || key.x < minimum.x || key.y < minimum.y ||
                key.x > maximum.x || key.y > maximum.y) {
                continue;
            }

            for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount;
                 ++direction) {
                TerrainWorldMergeRequestCell(state, index, direction, target);
            }
        }

        if (!target.requested || state.groupTerrains == nullptr) {
            continue;
        }

        if (auto added = state.groupTerrains->TryPushBack(neighbor.terrainGuid); !added) {
            Log::Error(LogTerrainTools,
                       "Terrain {Neighbor} was asked to follow the edge of terrain {Terrain}, but "
                       "it could not be listed for processing: {Error}",
                       neighbor.terrainGuid, state.info.TerrainGuid(),
                       ErrorCodeName(added.Error()));
            state.Fail(added.Error());
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
