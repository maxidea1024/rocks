#pragma once

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct FieldEditorMeta;

} // namespace rocks

namespace rocks::editor {

class InspectorValueEditors;

// 머티리얼 에셋 참조 칸의 등록 주인 이름이다(InspectorValueEditors::UnregisterOwner).
inline constexpr StringView MaterialReferenceCellOwner = "EditorMaterial";

// 등록된 참조 선언이 받는 에셋 형식이다(번역 입력 모으기 MaterialCookSources와 같은 형식).
TypeId MaterialReferenceAssetType(const material::MaterialAssetReferenceField& reference) noexcept;

// role의 참조가 받는 에셋 형식이다. Opaque는 선언마다 형식이 달라 빈 값이다
// (MaterialReferenceAssetType으로 구한다).
TypeId MaterialReferenceRoleType(material::MaterialAssetReferenceRole role) noexcept;

// MaterialAssetReference 필드 field가 받는 에셋 형식이다(Docs/Design/MaterialEditor MED24). 노드
// 속성은 지금 등록된 노드 정의(모듈이 등록한 노드 포함)의 참조 선언(MaterialAssetReferenceField —
// 배열 원소의 필드 포함)이, 선언이 없는 필드(머티리얼 에셋의
// 필드, Layer Stack의 배열 원소, 곡선 atlas 행의 곡선)는 여기의 표가 정한다. 대상 에셋 형식이 아직
// 없는 필드(specular profile 등)는 빈 값이다 — 칸은 읽기 전용이다.
Optional<TypeId> MaterialReferenceType(const Guid& field) noexcept;

// 받는 형식이 여럿인 필드의 거름이다. 없으면 null이다. 미리보기 메시는 StaticMesh와 SkeletalMesh를
// 받는다(UE UMaterialInterface::PreviewMesh AllowedClasses). 이때 MaterialReferenceType은
// Asset이다.
const FieldEditorMeta* MaterialReferenceFilters(const Guid& field) noexcept;

// MaterialAssetReference 행을 에셋 칸 하나로 보이게 등록한다(썸네일·선택기·끌어 놓기, 멤버 행
// 없음). 오류: InspectorValueEditors::RegisterStruct의 오류.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)RegisterMaterialReferenceCell(inspector->ValueEditors());
//   ...
//   inspector->ValueEditors().UnregisterOwner(MaterialReferenceCellOwner);
Result<void> RegisterMaterialReferenceCell(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
