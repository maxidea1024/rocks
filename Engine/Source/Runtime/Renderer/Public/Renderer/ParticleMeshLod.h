#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderMeshParticleBatch.h>

// mesh 입자의 LOD 고르기와 메시 구다(Docs/Design/Renderer 53.13c절 3 — UE ComputeStaticMeshLOD·
// NiagaraSortKeyGen.usf CullParticle). 화면 크기는 ComputeBoundsScreenRadiusSquared(TerrainLod.h)로
// 잰다.
//
// 사용 예:
//   const ParticleMeshSphere sphere = ParticleMeshObjectSphere(settings, bounds, localToWorld);
//   const float size = ComputeBoundsScreenRadiusSquared(sphere.center, sphere.radius, viewOrigin,
//                                                       viewToClip);
//   const uint32 lod = SelectParticleMeshLod(mesh.lods, mesh.lodDistanceFactor * viewFactor, size);
namespace rocks::render {

// 월드 구(cm)다.
struct ParticleMeshSphere {
    Vec3d center{};
    double radius = 0.0;
};

// 화면 반지름²으로 고른 LOD다: 뒤에서부터 (화면 크기 × 배율 / 2)²이 화면 반지름²보다 큰 첫 LOD,
// 없으면 0이다. 입자마다 고를 때도 같은 함수라 모든 입자가 정확히 한 LOD에 든다.
ROCKS_RENDERER_API uint32 SelectParticleMeshLod(Span<const RenderMeshParticleLod> lods,
                                                double distanceFactor,
                                                float screenRadiusSquared) noexcept;

// 물체 원점에 둔 메시 하나의 구다(LOD 방식 ObjectOrigin). bounds는 메시 local bounds다.
ROCKS_RENDERER_API ParticleMeshSphere
ParticleMeshObjectSphere(const RenderMeshParticleSettings& settings,
                         const RenderLocalBounds& bounds, const Mat4d& localToWorld) noexcept;

// 입자 하나의 메시 구다. 위치·회전·배율은 시뮬레이션 공간 값이고 worldOffset은 메시 공간이 아닌
// offset의 월드 벡터다. facing이 돌린 방향과 카메라 offset은 넣지 않는다(UE CullParticle과 같다).
ROCKS_RENDERER_API ParticleMeshSphere ParticleMeshParticleSphere(
    const RenderMeshParticleSettings& settings, const RenderLocalBounds& bounds,
    const Mat4d& localToWorld, const Vec3d& position, const Quat& rotation, const Vec3& scale,
    const Vec3d& worldOffset) noexcept;

// 메시 offset의 월드 벡터다. offset이 메시 공간이면 0이다.
ROCKS_RENDERER_API Vec3d ParticleMeshWorldOffset(const RenderMeshParticleSettings& settings,
                                                 const Mat4d& localToWorld) noexcept;

} // namespace rocks::render
