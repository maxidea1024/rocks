#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTargetWeights.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTethers.h>

// 천 쿠킹의 tether(long range attachment) 만들기다(Docs/Design/ClothSimulation 8.4절 — UE
// FClothTetherData::GenerateTethers, ClothTetherData.cpp).
namespace rocks {

// 고정(kinematic) 판정 문턱이다(UE FClothTetherData::KinematicDistanceThreshold — 미만이면 고정).
inline constexpr float ClothKinematicThreshold = 0.1f;

// 동적 정점 하나가 받는 tether 상한이다(UE FClothTetherDataPrivate::MaxNumAttachments).
inline constexpr uint32 ClothMaxTetherAttachments = 4;

// config가 tether를 요구하는지다(UE UChaosClothConfig::NeedsTethers — tetherStiffness low·high 중
// 하나 > 0).
ROCKS_MESHTOOLS_API bool ClothNeedsTethers(const ClothConfig& config) noexcept;

// sim 메시(positions·indices)와 밀어 넣은 map(maps)으로 tether를 만든다. 두 출력을 먼저 비우고,
// config가 tether를 요구하면 useGeodesicDistance가 고른 쪽만 채운다. 고정 판정 map은
// TetherEndsMask, 없으면 MaxDistance이고, 둘 다 없거나 값 수가 정점 수와 다르면 tether가 없다(UE
// 그대로). 순서·묶음은 UE와 같다(8.4절). scratch는 이웃 표·섬·거리 표에 쓴다.
//
// 사용 예:
//   if (auto built = BuildClothTethers(mesh.positions.View(), mesh.indices.View(),
//                                      mesh.weightMaps.View(), config, scratch,
//                                      mesh.euclideanTethers, mesh.geodesicTethers); !built) { ...
//                                      }
//
// 오류: index 수가 3의 배수가 아니거나 index 값이 정점 수 이상이면 InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
BuildClothTethers(Span<const Vec3> positions, Span<const uint32> indices,
                  Span<const ClothTargetWeights> maps, const ClothConfig& config,
                  Allocator& scratch, ClothTethers& euclidean, ClothTethers& geodesic) noexcept;

} // namespace rocks
