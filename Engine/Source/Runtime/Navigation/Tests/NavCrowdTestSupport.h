#pragma once

// DetourCrowd 시험 도우미다(Docs/Design/Navigation 7.7절). Recast 헤더를 보므로 BD29 예외 시험 파일
// (FoundationTests.Build.cs GlobalStateDirectSources)만 include한다.
#include "../Private/NavCoordinates.h"
#include "../Private/NavMeshState.h"
#include "NavTestGeometry.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMeshGenerationSettings.h>

#include <DetourCrowd.h>

namespace rocks::test::nav_crowd_test_support {

// crowd 질의의 투영 범위다(cm — Recast 반 크기).
inline constexpr float QueryExtentHorizontal = 50.0f;
inline constexpr float QueryExtentVertical = 250.0f;

// agent 회피 group 기본(UE `ICrowdAgentInterface` — group 1, 모든 group을 피하고 무시하는 group
// 없음)과 회피 범위 배수 1이다.
inline constexpr unsigned int DefaultAvoidanceGroup = 1;
inline constexpr unsigned int DefaultGroupsToAvoid = 0x7fffffff;
inline constexpr unsigned int DefaultGroupsToIgnore = 0;
inline constexpr float DefaultAvoidanceQueryMultiplier = 1.0f;

// 값을 0으로 채우고 회피 group·배수만 UE 기본으로 둔 agent 매개변수다.
inline dtCrowdAgentParams DefaultAgentParams() noexcept {
    dtCrowdAgentParams params{};
    params.avoidanceQueryMultiplier = DefaultAvoidanceQueryMultiplier;
    params.avoidanceGroup = DefaultAvoidanceGroup;
    params.groupsToAvoid = DefaultGroupsToAvoid;
    params.groupsToIgnore = DefaultGroupsToIgnore;
    return params;
}

// dtCrowd를 범위 끝에서 푼다.
struct CrowdHolder {
    dtCrowd* crowd = nullptr;

    CrowdHolder() noexcept : crowd(dtAllocCrowd()) {
    }

    ~CrowdHolder() {
        dtFreeCrowd(crowd);
    }

    CrowdHolder(const CrowdHolder&) = delete;
    CrowdHolder& operator=(const CrowdHolder&) = delete;
};

// Rocks 점을 navmesh에 투영한다(결과는 Recast 좌표).
inline bool Project(const dtCrowd& crowd, const NavMesh::State& state, const dtQueryFilter& filter,
                    const Vec3d& point, dtPolyRef* ref, float* nearest) noexcept {
    float recast[3];
    navigation::ToRecastPoint(point, state.origin, recast);
    const float extent[3] = {QueryExtentHorizontal, QueryExtentVertical, QueryExtentHorizontal};
    const dtStatus status =
        crowd.getNavMeshQuery()->findNearestPoly(recast, extent, &filter, ref, nearest);
    return dtStatusSucceed(status) && *ref != 0;
}

// navmesh 기본 filter의 heuristic 배율이다(crowd 관리자가 넘길 값 — UE getModifiedHeuristicScale).
inline float DefaultHeuristicScale(const NavMesh::State& state) noexcept {
    return state.filter.HeuristicScale(state.generation.heuristicScale);
}

// Gate 복도다: 긴 복도(작은 tile) 가운데 아래 반쪽에 Gate area 띠가 있다.
inline constexpr double GateCorridorHalfWidth = 300.0; // cm
inline constexpr double GateCorridorLength = 30000.0;  // cm
inline constexpr float GateTileSize = MinNavTileSize;  // cm

// 긴 복도 가운데의 Gate 띠다(아래 반쪽만 — 시험 줄 LaneY가 지난다). 진입 비용 5000이면 위쪽 반으로
// 돌아간다.
inline constexpr double GateStartX = 14000.0; // cm
inline constexpr double GateEndX = 14400.0;   // cm
inline constexpr float GateEnteringCost = 5000.0f;
inline constexpr uint8 Gate = NavFirstProjectArea;

// Gate area(진입 비용 5000) 하나를 둔 area 표다.
struct GateAreas {
    GateAreas() noexcept : pool(allocator) {
        ready = pool.Initialize().IsOk();
        auto name = pool.TryIntern(StringView("Gate", 4));
        ready = ready && name.IsOk();
        NavAreaDefinition gate;
        gate.name = name ? name.Value() : Name();
        gate.defaultCost = 1.0f;
        gate.fixedAreaEnteringCost = GateEnteringCost;
        Result<NavAreaTable> created =
            NavAreaTable::Create(&pool, Span<const NavAreaDefinition>(&gate, 1));
        ready = ready && created.IsOk();
        if (created) {
            table = created.Value();
        }
    }

    ~GateAreas() {
        CHECK(pool.Shutdown());
    }

    SystemAllocator allocator;
    NamePool pool;
    NavAreaTable table;
    bool ready = false;
};

inline NavMesh GateCorridor(const NavAreaTable& table) noexcept {
    NavGeometry geometry;
    (void)nav_test_geometry::AddFloor(geometry, 0.0, -GateCorridorHalfWidth, GateCorridorLength,
                                      GateCorridorHalfWidth, 0.0);
    (void)geometry.AddBoxModifier(
        Box<double>(Vec3d(GateStartX, -GateCorridorHalfWidth - 100.0, -50.0),
                    Vec3d(GateEndX, 0.0, 50.0)),
        Transform(), Gate);
    NavMeshGenerationSettings generation;
    generation.tileSize = GateTileSize;
    Result<NavMesh> built = nav_test_geometry::BuildIn(
        geometry,
        nav_test_geometry::Bounds(0.0, -GateCorridorHalfWidth, -100.0, GateCorridorLength,
                                  GateCorridorHalfWidth, 400.0),
        NavAgentSettings{}, generation, table);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

// 통로가 Gate area 다각형을 지나는가.
inline bool CrossesGate(const NavMesh::State& state, const dtPolyRef* path, int count) noexcept {
    for (int i = 0; i < count; ++i) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        state.mesh->getTileAndPolyByRefUnsafe(path[i], &tile, &poly);
        if (poly->getArea() == Gate) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::test::nav_crowd_test_support
