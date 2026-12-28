#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 켜진 WPO가 있는 정적 메시를 넣는 방식이다(4.7절, r.RayTracing.Geometry.StaticMeshes.WPO).
enum class RayWorldOffsetMode : uint8 {
    // 넣지 않는다.
    Exclude = 0,
    // 인스턴스마다 변위를 평가한다.
    Evaluate = 1,
    // 변위가 없는 모양을 넣는다.
    Undeformed = 2
};

inline constexpr int32 RayWorldOffsetModeCount = 3;

// 광선 추적 장면의 설정이다(Docs/Design/RayScene 4.5절 — CVar render.ray_scene.*).
struct RaySceneSettings {
    // 거짓이면 장면을 만들지 않고 모든 기능이 거리장 추적으로 간다.
    bool enabled = true;
    // 카메라에서 상자까지 이 거리(cm)보다 먼 인스턴스를 뺀다(r.RayTracing.Culling.Radius).
    double cullingRadius = 30000.0;
    // 이 각(도)보다 작게 보이는 인스턴스를 뺀다. 0이면 각으로 가리지 않는다
    // (r.RayTracing.Culling.Angle).
    double cullingAngleDegrees = 1.0;
    // 한 프레임에 빌드하는 메시 삼각형의 상한이다. 첫 메시는 상한보다 커도 빌드한다.
    uint32 buildTrianglesPerFrame = 2000000;
    // 장면(TLAS)을 추적 속도보다 빌드 속도를 앞세워 만든다.
    bool fastBuild = false;
    // skinned 메시를 넣는다.
    bool skinnedMeshes = true;
    RayWorldOffsetMode worldOffset = RayWorldOffsetMode::Evaluate;
    // 카메라에서 이 거리(cm)에 경계 구의 반지름을 더한 것보다 먼 WPO 메시는 변위가 없는 모양이다.
    // 0이면 거리로 가르지 않는다(r.RayTracing.Geometry.StaticMeshes.WPO.CullingRadius).
    double worldOffsetRadius = 12000.0;
    // 인스턴스 묶음을 넣는다(r.RayTracing.Geometry.InstancedStaticMeshes — 4.9절).
    bool instancedMeshes = true;
    // 스플라인 메시를 넣는다(r.RayTracing.Geometry.SplineMeshes — 4.10절).
    bool splineMeshes = true;
    // 지형을 넣는다(r.RayTracing.Geometry.Landscape).
    bool terrain = true;
    // 화면의 지형 LOD에 더하는 값이다(r.RayTracing.Geometry.Landscape.LODBias).
    uint32 terrainLodBias = 0;
    // 이 LOD까지는 WPO가 있는 지형의 정점을 프레임마다 다시 쓴다. −1이면 모양이 바뀔 때만 쓴다
    // (r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame).
    int32 terrainWpoLastLod = 0;
    // 마스크 머티리얼의 구멍을 광선이 지나간다(8.2절). 거짓이면 구멍 없는 면이다.
    bool opacity = true;
    // 불투명도 테이블의 합의 상한(MB)이다.
    uint32 opacityMemoryMegabytes = 64;
    // 한 프레임에 평가하는 작은 삼각형 수의 상한이다.
    uint32 opacityEvaluationsPerFrame = 2000000;

    bool operator==(const RaySceneSettings&) const noexcept = default;
};

// 장치와 셰이더 집합이 광선 추적 장면을 만들 수 있는가다(RaySceneCapsOf).
struct RaySceneCaps {
    bool supported = false;
    // 프로젝트의 셰이더 집합이 히트에서 머티리얼을 평가하는 셰이더를 쿠킹했다(대상 프로필의
    // shaderSettings.rayHitMaterials — 8.3.4절).
    bool hitMaterials = false;
    // 엔진 셰이더 집합에 경로 추적의 셰이더가 있다(10.1절).
    bool pathTracing = false;
};

} // namespace rocks::render
