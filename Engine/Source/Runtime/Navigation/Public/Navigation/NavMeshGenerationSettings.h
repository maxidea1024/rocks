#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Navigation/NavRegionPartitioning.h>

namespace rocks {

// 생성 설정 기본값이다(UE ARecastNavMesh 기본 — Docs/Design/Navigation 2.2절). 거리는 cm다.
inline constexpr float DefaultNavTileSize = 1000.0f;
inline constexpr float DefaultNavCellSize = 19.0f;
inline constexpr float DefaultNavCellHeight = 10.0f;
inline constexpr float DefaultNavMinRegionArea = 0.0f;
inline constexpr float DefaultNavMergeRegionSize = 400.0f;
inline constexpr float DefaultNavMaxSimplificationError = 1.3f;
inline constexpr uint32 DefaultNavMaxSearchNodes = 2048;
inline constexpr float DefaultNavHeuristicScale = 0.999f;
// 값 범위다(2.2절): tile 최소 크기(UE TileSizeUU ClampMin), cell 크기·높이 범위, 검색 node
// 하한(Detour node hash 크기가 maxNodes / 4라 4보다 작으면 hash가 비어 깨진다)·상한(Detour node
// 번호가 16 bit), heuristic 배율 하한(UE ClampMin 0.1).
inline constexpr float MinNavTileSize = 300.0f;
inline constexpr float MinNavCellSize = 1.0f;
inline constexpr float MaxNavCellSize = 1024.0f;
inline constexpr uint32 MinNavSearchNodes = 4;
inline constexpr uint32 MaxNavSearchNodes = 65535;
inline constexpr float MinNavHeuristicScale = 0.1f;

// navmesh 생성·질의 설정이다(Docs/Design/Navigation 2.2절 — UE ARecastNavMesh의 생성 속성).
// 고정 값(다각형 꼭짓점 6, detail 표본 600 cm·오차 1 cm, 가장자리 길이 1200 cm / cellSize)은 설정이
// 아니다(UE와 같다).
//
// 사용 예:
//   NavMeshGenerationSettings generation;   // UE 기본(tile 1000, cell 19×10)
//   generation.partitioning = NavRegionPartitioning::Monotone;
ROCKS_STRUCT()
struct NavMeshGenerationSettings {
    ROCKS_GENERATED_BODY()

    // tile 한 변(cm)이다. tile 하나가 빌드·다시 짓기 단위다. 300 이상.
    ROCKS_PROPERTY(Edit, Category = "Generation", Min = 300, Units = "Centimeters")
    float tileSize = DefaultNavTileSize;
    // voxel 수평 크기(cm)다. [1, 1024].
    ROCKS_PROPERTY(Edit, Category = "Generation", Min = 1, Max = 1024, Units = "Centimeters")
    float cellSize = DefaultNavCellSize;
    // voxel 높이(cm)다. [1, 1024].
    ROCKS_PROPERTY(Edit, Category = "Generation", Min = 1, Max = 1024, Units = "Centimeters")
    float cellHeight = DefaultNavCellHeight;
    // 이보다 작은 고립 region(한 변 cm — 넓이는 제곱)은 지운다. 0 이상.
    ROCKS_PROPERTY(Edit, Category = "Generation", Min = 0, Units = "Centimeters")
    float minRegionArea = DefaultNavMinRegionArea;
    // 이보다 작은 region(한 변 cm)은 이웃과 합친다. 0 이상.
    ROCKS_PROPERTY(Edit, Category = "Generation", Min = 0, Units = "Centimeters")
    float mergeRegionSize = DefaultNavMergeRegionSize;
    // 윤곽 단순화 최대 오차(voxel)다. 0 이상.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Generation", Min = 0)
    float maxSimplificationError = DefaultNavMaxSimplificationError;
    // region 분할 방식이다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Generation")
    NavRegionPartitioning partitioning = NavRegionPartitioning::Watershed;
    // 경로 찾기 node pool 크기이자 경로 통로 버퍼 크기다. [4, 65535].
    ROCKS_PROPERTY(Edit, Category = "Query", Min = 4, Max = 65535)
    uint32 maxSearchNodes = DefaultNavMaxSearchNodes;
    // A* heuristic 배율이다(1보다 작으면 최단 경로, 크면 빠르지만 덜 곧다). 0.1 이상.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Query", Min = 0.1)
    float heuristicScale = DefaultNavHeuristicScale;
    // 질의 범위 높이에 더하는 값(cm)이다(UE VerticalDeviationFromGroundCompensation). 0 이상.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Query", Min = 0, Units = "Centimeters")
    float verticalDeviationFromGroundCompensation = 0.0f;

    // 값이 범위 안이고 유한한지 본다. 실패(InvalidArgument): 범위 밖·비유한 값·모르는 분할 방식
    // (조용히 고치지 않는다 — 결정 ND5).
    ROCKS_NAVIGATION_API static Result<void>
    Validate(const NavMeshGenerationSettings& settings) noexcept;

    friend constexpr bool operator==(const NavMeshGenerationSettings&,
                                     const NavMeshGenerationSettings&) noexcept = default;
};

} // namespace rocks
