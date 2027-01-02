#pragma once

#include <Core/Result.h>

namespace rocks::editor {

struct MeshMaterialMasks;
struct PreviewStaticMesh;

// 그리는 메시의 머티리얼이 가진 물리 재질 마스크를 읽는다(Docs/Design/MeshEditor 21.3절 3·7). 물리
// 재질 칸이 비어 있어도 읽는다. 머티리얼 인스턴스는 부모의 마스크를 쓰지 않는다(질의와 같은 규칙).
// 그림이 없는 마스크는 조용히 넘긴다. 읽지 못했거나 마스크의 UV 채널이 없는 렌더 LOD가 있으면 그
// 슬롯을 빼고 Warning을 남긴다. 오류: 할당 실패.
//
// 사용 예(MeshPreview::VisitStaticMesh 안):
//   MeshMaterialMasks masks(allocator);
//   const Result<void> read = ReadMeshMaterialMasks(mesh, masks);
Result<void> ReadMeshMaterialMasks(const PreviewStaticMesh& mesh, MeshMaterialMasks& out) noexcept;

} // namespace rocks::editor
