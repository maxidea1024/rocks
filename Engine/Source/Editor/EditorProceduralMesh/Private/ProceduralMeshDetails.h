#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class InspectorClassLayouts;
class InspectorLayoutBuilder;

// 절차 메시 배치의 등록 주인과 단추 행의 자리다.
inline constexpr StringView ProceduralMeshLayoutOwner = "EditorProceduralMesh";
inline constexpr StringView ProceduralMeshCategory = "Procedural Mesh";
inline constexpr StringView CreateStaticMeshRowTag = "CreateStaticMesh";

// ProceduralMeshComponent의 Details에 "Create Static Mesh" 단추를 넣는다(Docs/Design/DynamicMesh
// 4.7절 — UE FProceduralMeshComponentDetails). 여럿을 골랐으면 첫 컴포넌트를 저장한다. 에셋을 다룰
// 재료가 없는 보기(시험 화면 등)면 넣지 않는다. 오류: 할당 실패, 배치 기록의 한계.
Result<void> LayoutProceduralMesh(InspectorLayoutBuilder& layout) noexcept;

// 배치를 ProceduralMeshLayoutOwner 이름으로 올린다. 오류는 InspectorClassLayouts::Register와 같다.
// 내릴 때는 UnregisterOwner(ProceduralMeshLayoutOwner)다.
Result<void> RegisterProceduralMeshLayout(InspectorClassLayouts& layouts) noexcept;

} // namespace rocks::editor
