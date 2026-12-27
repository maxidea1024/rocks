#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

// 고른 액션으로 입력 컨텍스트 에셋을 만든다(Docs/Design/InputActions 9.3절 "Create an Input
// Context" — UE FAssetTypeActions_InputAction::GetActions).
//
// 사용 예:
//   String folder(allocator);
//   String name(allocator);
//   (void)SuggestInputContextPath(session, actions[0], folder, name);   // "JumpContext"
//   ... 사용자가 이름을 확정한 뒤 ...
//   AssetOperationReport report(allocator);
//   auto made = CreateInputContext(session, path, actions, report);
//
// 스레드: 에셋 세션의 소유 스레드 전용이다.

// action으로 만들 컨텍스트를 둘 폴더와 비어 있는 이름("<액션 이름>Context", 차 있으면 뒤에
// 번호)이다. 액션이 고쳐 저장할 수 없는 곳(엔진 콘텐츠)에 있으면 /Game이다. 오류: 색인에 없는
// 액션 NotFound, EditorAssetSession::FindFreePath의 오류, 할당 실패.
Result<void> SuggestInputContextPath(EditorAssetSession& session, AssetId action, String& folder,
                                     String& name) noexcept;

// path에 새 컨텍스트를 만들어 저장하고 그 id를 준다. 액션마다 빈 키 매핑 하나를 고른 차례로 넣고,
// 되풀이된 액션은 한 번만 넣는다. path가 차 있으면 다음 빈 경로다. 되돌리기 기록 하나다.
// 실패하면 만든 것이 남지 않는다.
//
// 오류: 액션이 비면 InvalidArgument, 입력 액션이 아닌 에셋이 섞이면 TypeMismatch, 액션을 열지
// 못하면 그 오류, EditorAssetSession::CreateAsset의 오류.
Result<AssetId> CreateInputContext(EditorAssetSession& session, StringView path,
                                   Span<const AssetId> actions,
                                   AssetOperationReport& report) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
