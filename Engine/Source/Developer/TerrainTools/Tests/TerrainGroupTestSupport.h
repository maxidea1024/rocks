#pragma once

// LOD 그룹 이웃 시험의 공용 틀이다(Docs/Design/Terrain 9.3.1절 — 에디터 데이터 빌드): 한 지형의
// 높이 무늬를 여러 지형으로 나눠 만들고, 그 병합 결과를 한 지형의 결과와 견준다.
// TerrainGroupNeighborsTests, TerrainEditorGroupWatchTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainNeighborEdges.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_group {

using namespace terrain_component_ops;

inline constexpr uint32 GroupKey = 5;
inline constexpr double GroupComponentLength = PartsQuads * TerrainCreateParams::DefaultScale;

// 한 지형에서 떼어 낸 조각이다(칸 단위). first는 한 지형에서의 첫 칸이다.
struct GroupPiece {
    IntVec2 first;
    int32 countX = 1;
    int32 countY = 1;
};

// 조각의 자리에 그 조각의 높이 무늬를 가진 지형을 만들고 병합한다. 그룹 키는 0이다. 한 지형의 첫
// 정점은 world 원점이다. level이 null이면 persistent Level이다.
inline Guid GroupCreatePiece(World& world, const GroupPiece& piece,
                             ObjectHandle level = {}) noexcept {
    TerrainCreateParams params = PartsParams(piece.countX, piece.countY);
    params.location = Vec3d((piece.first.x + piece.countX * 0.5) * GroupComponentLength,
                            (piece.first.y + piece.countY * 0.5) * GroupComponentLength, 0.0);
    params.level = level;
    const usize width = static_cast<usize>(params.sizing.VertexCountX());
    const usize height = static_cast<usize>(params.sizing.VertexCountY());
    Array<uint16> heights(TerrainAllocator());
    if (!heights.TryResize(width * height)) {
        return Guid{};
    }

    const usize firstX = static_cast<usize>(piece.first.x * PartsQuads);
    const usize firstY = static_cast<usize>(piece.first.y * PartsQuads);
    for (usize y = 0; y < height; ++y) {
        for (usize x = 0; x < width; ++x) {
            heights[y * width + x] = PartsHeight(firstX + x, firstY + y);
        }
    }

    return PartsCreate(world, params, heights.View());
}

// object의 필드 하나를 사용자 편집으로 쓴다(Transaction은 부르는 쪽).
inline bool GroupEditField(World& world, TypeId type, ObjectHandle object, const char* name,
                           const FieldValue& value) noexcept {
    auto lease = world.Objects().Types().Acquire(type);
    PropertyPathBuffer path;
    if (!lease || !ParsePropertyPath(lease.Value(), StringView(name), path)) {
        return false;
    }

    const ObjectHandle targets[] = {object};
    return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                     EditChangeKind::Committed, EditOrigin::User)
        .IsOk();
}

inline ObjectHandle GroupOwner(World& world, const Guid& guid) noexcept {
    const TerrainInfo* info = PartsInfo(world, guid);
    return info != nullptr ? info->Owner() : ObjectHandle{};
}

inline bool GroupSetKey(World& world, const Guid& guid, uint32 key) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    value.kind = ValueKind::UInt32;
    value.unsignedInteger = key;
    return GroupEditField(world, ObjectTypeIdOf<TerrainProxy>(), GroupOwner(world, guid),
                          "lodGroupKey", value);
}

// 지형 root의 relativeTransform 멤버 하나를 쓴다.
inline bool GroupSetRoot(World& world, const Guid& guid, const char* name, double number) noexcept {
    auto root = world.With<Actor>(GroupOwner(world, guid),
                                  [](Actor& actor) noexcept { return actor.RootComponent(); });
    SystemAllocator allocator;
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return root &&
           GroupEditField(world, ObjectTypeIdOf<SceneComponent>(), root.Value(), name, value);
}

// 지형의 첫 edit layer에서 rect의 높이를 value로 쓴다. 병합은 예약만 한다.
inline bool GroupWriteHeights(World& world, const Guid& guid, const TerrainVertexRect& rect,
                              uint16 value, TerrainChangeSink& sink) noexcept {
    Array<uint16> values(TerrainAllocator());
    const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                        static_cast<usize>(rect.max.y - rect.min.y + 1);
    if (!values.TryResize(count)) {
        return false;
    }

    for (uint16& height : values) {
        height = value;
    }

    {
        auto edit = TerrainWorldEdit::Open(world, guid, sink);
        if (!edit || !edit.Value().Data().WriteHeights(edit.Value().LayerAt(0).state.layerGuid,
                                                       rect, values.View())) {
            return false;
        }
    }

    return world.GetSubsystem<TerrainWorldSubsystem>()
        ->RequestFullMerge(guid, TerrainMergeKind::Heightmap)
        .IsOk();
}

// 조각의 병합 높이와 법선이 한 지형의 같은 자리와 같은지다.
inline bool GroupMatches(const Array<PartsValues>& whole, World& world, const Guid& guid,
                         IntVec2 first) noexcept {
    Array<PartsValues> parts(TerrainAllocator());
    if (!PartsRead(world, guid, parts) || parts.IsEmpty()) {
        return false;
    }

    for (const PartsValues& part : parts) {
        bool same = false;
        for (const PartsValues& expected : whole) {
            if (expected.key == part.key + first) {
                same = PartsSameArray(expected.heights, part.heights) &&
                       PartsSameArray(expected.normalX, part.normalX) &&
                       PartsSameArray(expected.normalY, part.normalY);
            }
        }

        if (!same) {
            return false;
        }
    }

    return true;
}

// key 칸 component의 direction 쪽 줄을 source 지형이 준 것처럼 손으로 넣는다(높이는 모두 value).
inline bool GroupPutRow(World& world, const Guid& guid, IntVec2 key, usize direction,
                        const Guid& source, uint16 value) noexcept {
    auto put = world.With<TerrainComponent>(
        PartsComponent(world, guid, key), [&](TerrainComponent& component) noexcept {
            TerrainNeighborEdge& edge = component.EditData()->neighborEdges.directions[direction];
            if (!edge.heights.TryResize(TerrainNeighborEdges::EdgeLength(direction, PartsQuads))) {
                return false;
            }

            for (uint16& height : edge.heights) {
                height = value;
            }

            edge.terrainGuid = source;
            return true;
        });
    return put && put.Value();
}

// key 칸 component에 저장된 이웃 줄의 수다. 읽지 못하면 방향 수보다 큰 값이다.
inline usize GroupRowCount(World& world, const Guid& guid, IntVec2 key) noexcept {
    usize count = TerrainNeighborEdges::DirectionCount + 1;
    (void)world.With<TerrainComponent>(
        PartsComponent(world, guid, key), [&](TerrainComponent& component) noexcept {
            const TerrainComponentEditData* data = component.EditData();
            if (data == nullptr) {
                return;
            }

            count = 0;
            for (const TerrainNeighborEdge& edge : data->neighborEdges.directions) {
                count += edge.IsEmpty() ? 0 : 1;
            }
        });
    return count;
}

} // namespace rocks::test::terrain_group

#endif // ROCKS_WITH_EDITOR_DATA
