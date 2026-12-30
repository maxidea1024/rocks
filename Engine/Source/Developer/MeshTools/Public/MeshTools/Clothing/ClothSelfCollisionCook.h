#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTargetWeights.h>

// 천 쿠킹의 자기 충돌 정점 고르기다(Docs/Design/ClothSimulation 8.5절 — UE
// FClothPhysicalMeshData::BuildSelfCollisionData).
namespace rocks {

// 자기 충돌 후보에서 빼는 MaxDistance 문턱이다(UE FPointWeightMap::IsBelowThreshold 기본값 — 이하면
// 뺀다).
inline constexpr float ClothSelfCollisionMaxDistanceThreshold = 0.1f;

// config가 자기 충돌 자료를 요구하는지다(UE UChaosClothConfig::NeedsSelfCollisionData —
// useSelfCollisionSpheres이고 반경 × cull 배수 > 0).
ROCKS_MESHTOOLS_API bool ClothNeedsSelfCollisionVertices(const ClothConfig& config) noexcept;

// 자기 충돌 정점을 out에 번호 오름차순으로 쓴다. config가 요구하지 않으면 빈 목록이다. MaxDistance
// map이 있으면 값이 문턱 이하인 정점은 후보에서 빠진다. 남은 후보를 번호 순서로 받아들이며 받아들인
// 정점과 (2 × 반경)보다 가까운 뒤 후보를 지운다(UE 거리² 정밀도 그대로 — 8.5절).
//
// 사용 예:
//   if (auto built = BuildClothSelfCollisionVertices(mesh.positions.View(), maps, config,
//                                                    mesh.selfCollisionVertices); !built) { ... }
//
// 오류: MaxDistance map 값 수가 정점 수와 다르면 InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
BuildClothSelfCollisionVertices(Span<const Vec3> positions, Span<const ClothTargetWeights> maps,
                                const ClothConfig& config, Array<int32>& out) noexcept;

} // namespace rocks
