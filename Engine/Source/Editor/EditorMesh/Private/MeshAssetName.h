#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditorAssetSession;

// asset 대표 객체의 에셋 이름(논리 경로 끝)을 out에 쓴다. 메시 편집기가 묻는 글과 알리는 글에
// 쓴다. 소유 스레드 전용이다.
//
// 사용 예:
//   String name(allocator);
//   if (auto named = MeshAssetName(session, mesh, name); !named) { return named; }
//
// 오류: 열린 패키지의 객체가 아님 NotFound, 할당의 오류.
Result<void> MeshAssetName(EditorAssetSession& assets, ObjectHandle asset, String& out) noexcept;

} // namespace rocks::editor
