#pragma once

#include <Animation/BoneHierarchy.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

#include "SkeletalMeshLodBuild.h"

// 스킨 메시의 LOD를 쿠킹할 때 메시에서 옮겨 두는 값과 너겟 키다(Docs/Design/MeshAnimationAssets
// 6.7.2절 7). 쿠킹하는 메시와, 조립 메시의 부품으로 쓰는 메시가 함께 쓴다.
namespace rocks::mesh_cook {

// 빌드가 쓰는 본 계층 사본이다(이름·부모·기준 pose — 읽기 Borrow 밖에서 빌드한다).
Result<void> CopyBones(const BoneHierarchy& source, BoneHierarchy& out) noexcept;

// 메시 본(이름 원문·부모·기준 pose 비트)을 키에 쓴다.
Result<void> WriteBonesKey(NuggetKeyWriter& writer, NamePool& names,
                           const BoneHierarchy& bones) noexcept;

// LOD 하나의 빌드를 정하는 값(고른 원본·빌드 설정·섹션 정보·축소·뺄 본)을 키에 쓴다. reduceFrom은
// 줄일 앞 LOD의 쿠킹 LOD 번호이고 없으면 MeshNoIndex다.
Result<void> WriteSkeletalLodInputKey(NuggetKeyWriter& writer, const CookContext& context,
                                      NamePool& names, const SkeletalMesh& mesh,
                                      const SkeletalLodPlan& plan, uint32 reduceFrom) noexcept;

} // namespace rocks::mesh_cook
