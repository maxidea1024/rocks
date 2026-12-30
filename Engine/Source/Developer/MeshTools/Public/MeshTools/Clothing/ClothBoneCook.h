#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTargetWeights.h>
#include <Mesh/SkeletalMesh/Clothing/ClothVertexBones.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>

// 천 쿠킹의 bone·본 번호·기준 본·고정 정점 수 계산이다(Docs/Design/ClothSimulation 8.3절 2–5).
namespace rocks {

// 고정 정점 수 문턱이다(UE CalculateInverseMasses의 SMALL_NUMBER — MaxDistance 값이 이보다 작으면
// 고정).
inline constexpr float ClothFixedVertexThreshold = 1.0e-8f;

// 기준 본 판정의 가중 본 문턱이다(UE CalculateReferenceBoneIndex의 SMALL_NUMBER — 가중치가 이보다
// 커야 가중 본).
inline constexpr float ClothWeightedBoneThreshold = 1.0e-8f;

// 정점마다 influenceCount 안에서 처음 가중치 0인 칸 앞까지로 수를 줄이고, 그 뒤 칸을
// (ClothUnusedBoneSlot, 0)으로 쓴다(UE CalculateNumInfluences — 실제로는 가중치만 본다, 8.2절).
//
// 사용 예: if (auto done = NormalizeClothBoneData(lod.simMesh.boneData.View()); !done) { ... }
//
// 오류: influenceCount가 ClothMaxBoneInfluences를 넘으면 InvalidArgument(로드 검증이 막는다).
ROCKS_MESHTOOLS_API Result<void> NormalizeClothBoneData(Span<ClothVertexBones> boneData) noexcept;

// usedBoneNames마다 메시 본 번호를 찾아 out에 쓴다(UE RefreshBoneMapping). 없는 이름은 UE처럼 본
// 0(루트)으로 두고 수를 센다 — 돌려준 값이 0보다 크면 처리기가 Warning ClothBoneMissing을 낸다.
//
// 사용 예:
//   auto missing = ResolveClothUsedBones(data.usedBoneNames.View(), mesh.bones,
//                                        data.usedBoneIndices);
//
// 오류: 할당 실패. 실패하면 out은 부분적으로 채워질 수 있다.
ROCKS_MESHTOOLS_API Result<uint32> ResolveClothUsedBones(Span<const Name> usedBoneNames,
                                                         const BoneHierarchy& bones,
                                                         Array<int32>& out) noexcept;

// 천의 기준 본(시뮬레이션 공간 루트)이다(UE CalculateReferenceBoneIndex). 모든 LOD의 가중 본
// (usedBoneIndices로 옮긴 메시 본 번호)이 공유하는 가장 깊은 조상이고, 가중 본이 없으면 0이다.
// bones는 루트가 하나이고 번호 0인 계층이다(ValidateBoneHierarchy). scratch는 경로 표에 쓴다.
//
// 사용 예:
//   auto reference = ClothReferenceBone(data.lods.View(), data.usedBoneIndices.View(), mesh.bones,
//                                       scratch);
//
// 오류: 가중 칸의 번호가 usedBoneIndices 범위 밖이거나 옮긴 본 번호가 메시 본 범위 밖이면
// InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<int32> ClothReferenceBone(Span<const ClothingLod> lods,
                                                     Span<const int32> usedBoneIndices,
                                                     const BoneHierarchy& bones,
                                                     Allocator& scratch) noexcept;

// MaxDistance map 값이 ClothFixedVertexThreshold보다 작은 정점 수다(map이 없으면 0 — 8.2절).
//
// 사용 예: lod.simMesh.fixedVertexCount = CountClothFixedVertices(lod.simMesh.weightMaps.View());
ROCKS_MESHTOOLS_API int32 CountClothFixedVertices(Span<const ClothTargetWeights> maps) noexcept;

} // namespace rocks
