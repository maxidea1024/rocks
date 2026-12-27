#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>

// 섹션 정보 표를 고치는 모듈 안 함수다(Docs/Design/MeshEditor 18.2절).
namespace rocks::mesh_sections {

// 섹션 groups개를 LOD from에서 읽히는 값으로 LOD lod에 모두 적는다. from과 lod는 같아도 된다.
// 자리를 잡지 못하면 표는 그대로다. 오류: 할당 실패.
Result<void> ListAllSections(Array<MeshSectionInfoEntry>& table, uint32 from, uint32 lod,
                             uint32 groups) noexcept;

} // namespace rocks::mesh_sections
