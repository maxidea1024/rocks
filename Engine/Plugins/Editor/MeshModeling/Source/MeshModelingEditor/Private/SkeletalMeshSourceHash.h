#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>

namespace rocks::editor {

class MeshEditorHost;

// 편집기가 연 스킨 메시의 LOD lod에서 편집 사본이 기대는 값의 해시다(Docs/Design/MeshModeling
// 3.4절): 원본의 요소 수와 속성, 본의 이름, 부모, 기준 자세. 사본을 읽거나 적용한 때의 값과 다르면
// 사본 밖에서 원본이 바뀐 것이다. 원본의 내용은 이미 해시되어 있으므로 읽지 않는다. 오류: 없는
// LOD이거나 원본이 없음 NotFound, 메시 빌리기와 이름 조회의 오류.
Result<ContentHash> HashSkeletalMeshSource(const MeshEditorHost& host, uint32 lod) noexcept;

} // namespace rocks::editor
