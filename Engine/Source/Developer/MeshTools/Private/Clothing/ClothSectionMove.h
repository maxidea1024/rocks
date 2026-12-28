#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <MeshTools/Clothing/ClothingEditing.h>

// LOD의 섹션 차례가 바뀔 때 천 바인딩을 옮긴다(Docs/Design/MeshEditor 10.14절 3·19.2절). LOD
// 임포트와 LOD 설정 편집이 함께 쓴다.
namespace rocks::cloth_section_move {

// lod의 바인딩을 모두 떼어 out 끝에 더한다. 오류: 할당 실패(아무것도 떼지 않는다).
Result<void> DetachCloth(SkeletalMesh& mesh, uint32 lod,
                         Array<SkeletalMeshClothBinding>& out) noexcept;

// 떼었던 bindings를 새 섹션에 붙인다. previousOf는 새 섹션마다의 옛 섹션 번호다(없으면
// MeshNoIndex). 붙이지 못한 천은 lost에 더한다. 오류: 할당 실패.
Result<void> AttachCloth(SkeletalMesh& mesh, uint32 lod,
                         Span<const SkeletalMeshClothBinding> bindings,
                         Span<const uint32> previousOf, Array<LostClothBinding>& lost) noexcept;

} // namespace rocks::cloth_section_move
