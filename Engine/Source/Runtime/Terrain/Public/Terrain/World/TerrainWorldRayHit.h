#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// TerrainWorldSubsystem::RayCast가 맞힌 자리다(Docs/Design/Terrain 2.7절 TN2c2b — world 공간).
//
// - distance: ray 매개변수 t(worldOrigin + t · worldDirection). worldDirection이 단위 벡터면 cm다.
// - position: 맞힌 world 점(cm).
// - normal: world 단위 법선. ray가 온 쪽을 향한다(UE Chaos heightfield raycast와 같다).
// - component: 맞힌 TerrainComponent handle.
// - quad: 맞힌 칸의 지형 quad 좌표(칸 왼쪽 위 정점 — 지형 정점 공간).
//
// 사용 예:
//   if (auto hit = subsystem->RayCast(guid, eye, forward, 100000.0)) {
//       brush.Move(hit->position);
//   }
struct TerrainWorldRayHit {
    double distance = 0.0;
    Vec3d position;
    Vec3d normal;
    ObjectHandle component;
    IntVec2 quad;
};

} // namespace rocks
