#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MeshSource/MeshSourceData.h>

namespace rocks {

class NamePool;
class StaticMesh;

} // namespace rocks

// 메시를 닫은 뒤에 빌드하려고 메시에서 옮겨 두는 값이다.
namespace rocks::mesh_cook {

// 원본의 속성 레코드를 옮긴다. bulk의 byte는 읽지 않는다. 오류: 할당 실패.
Result<void> CopyMeshSource(const MeshSourceData& source, MeshSourceData& out) noexcept;

// 머티리얼 슬롯마다의 importedSlotName을 out 뒤에 더한다. 오류: 이름을 읽지 못함, 할당 실패.
Result<void> CopySlotNames(const StaticMesh& mesh, NamePool& names, Array<String>& out) noexcept;

} // namespace rocks::mesh_cook
