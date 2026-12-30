#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <AnimationTools/SkeletonImport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/StructRefArray.h>

namespace rocks {

class MeshSource;
struct BoneHierarchy;
struct ClothingData;

namespace skeletal_mesh_import {

// 파일의 본으로 메시 본 계층을 만든다(이름 intern, 기준 자세 정규화, ValidateBoneHierarchy). out은
// 비어 있어야 한다. 메시 임포트와 스킨 가중치 임포트가 함께 쓴다.
//
// 오류: 이름 intern 오류는 failure.index = 본(code는 None), 계층 위반은 ValidateBoneHierarchy의
// 진단(role = Mesh), 할당 실패는 진단 없이 그 오류다. 실패하면 out은 버린다.
Result<void> InternBones(NamePool& names, Span<const SkeletonImportBone> source,
                         Allocator& allocator, BoneHierarchy& out,
                         SkeletonDiagnostic& failure) noexcept;

// 옛 본 번호 → 새 본 번호 테이블을 이름으로 만든다(없는 본은 NoParentBone). 번호가 하나라도 바뀌면
// 참이다.
Result<bool> MapBones(const BoneHierarchy& old, const BoneHierarchy& bones,
                      Array<int32>& out) noexcept;

// 천의 쓰는 본 번호와 기준 본을 새 메시 본에서 이름으로 다시 찾는다(UE
// UClothingAssetCommon::RefreshBoneMapping — 이름 수와 번호 수가 다르면 번호를 이름 수로 다시
// 만든다). 없는 이름은 루트 0이다(MeshAnimationAssets 6.7.3절 6).
Result<void> RemapClothBones(StructRefArray<ClothingData>& clothing, const BoneHierarchy& oldBones,
                             const BoneHierarchy& newBones) noexcept;

// mesh의 영향(기본 가중치와 가중치 프로필) 본 번호를 map[옛 번호]로 바꾼다(map의 없는 본은
// NoParentBone). 정점이 쓰는 본이 map에 없으면 거짓이다(그때 mesh는 일부가 바뀐 채라 버린다).
// 재임포트가 남길 LOD와 LOD 임포트, 스킨 가중치 임포트가 함께 쓴다(Docs/Design/MeshEditor 10장
// MXD18·MXD19, 11장 MXD25). 거짓일 때 missing이 있으면 map에 없던 옛 본 번호를 준다.
Result<bool> RemapInfluences(MeshSource& mesh, Span<const int32> map,
                             uint32* missing = nullptr) noexcept;

} // namespace skeletal_mesh_import
} // namespace rocks
