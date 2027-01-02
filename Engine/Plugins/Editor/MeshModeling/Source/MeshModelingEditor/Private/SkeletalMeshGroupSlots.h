#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

class MeshSource;

} // namespace rocks

namespace rocks::editor {

class MeshEditorHost;

// LOD lod의 원본 source에서 다각형 묶음(편집 사본의 머티리얼 번호)마다 그릴 머티리얼 슬롯을 out에
// 담는다. 쿠킹한 메시와 같은 규칙이다(ResolveSectionSlots). 메시에 없는 번호일 수 있다. 오류: 메시
// 빌리기와 이름 조회의 오류, 할당 실패.
Result<void> FindGroupSlots(const MeshEditorHost& host, uint32 lod, const MeshSource& source,
                            Array<uint32>& out) noexcept;

} // namespace rocks::editor
