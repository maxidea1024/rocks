#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>

// 섹션 정보 표를 고치는 모듈 안 함수다(Docs/Design/MeshEditor 18.2절).
namespace rocks::mesh_sections {

// 섹션 groups개를 LOD from에서 읽히는 값으로 LOD lod에 모두 적는다. from과 lod는 같아도 된다.
// 자리를 잡지 못하면 표는 그대로다. 오류: 할당 실패.
Result<void> ListAllSections(Array<MeshSectionInfoEntry>& table, uint32 from, uint32 lod,
                             uint32 groups) noexcept;

// 두 섹션 정보의 모든 필드가 같은지다.
bool SameSectionInfo(const MeshSectionInfo& left, const MeshSectionInfo& right) noexcept;

// LOD lod의 항목을 모두 지우고 섹션 values개를 적는다(values가 비면 지우기만 한다). 자리를 잡지
// 못하면 표는 그대로다. 오류: 할당 실패.
Result<void> ReplaceLodSections(Array<MeshSectionInfoEntry>& table, uint32 lod,
                                Span<const MeshSectionInfo> values) noexcept;

// count번 이후 LOD의 항목을 지운다. 지운 것이 있으면 참이다.
bool DropSectionInfoFrom(Array<MeshSectionInfoEntry>& table, usize count) noexcept;

// 섹션 번호 목록(SkeletalMeshSourceLod::sectionsToPrioritize)을 새 섹션 차례로 고친다. previousOf는
// 새 섹션마다의 옛 번호(없으면 MeshNoIndex)이고, 옛 번호 하나는 한 번만 나온다. 새 섹션이 없는
// 번호는 뺀다. 목록의 차례는 그대로다.
void RenumberSections(Array<int32>& sections, Span<const uint32> previousOf) noexcept;

// LOD lod의 항목을 지우고 뒤 LOD의 번호를 하나 줄인다(LOD를 지운 뒤).
void RemoveSectionInfoLod(Array<MeshSectionInfoEntry>& table, uint32 lod) noexcept;

} // namespace rocks::mesh_sections
