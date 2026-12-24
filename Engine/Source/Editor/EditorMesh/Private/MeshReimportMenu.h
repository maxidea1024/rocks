#pragma once

#include "MeshEditorWindow.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Mesh/SkeletalMesh/SkeletalMeshContent.h>

namespace rocks::ui {
class MenuBuilder;
} // namespace rocks::ui

namespace rocks::editor {

class MenuFillContext;

// 메시 편집기의 재임포트 요청과 스킨 메시의 펼침 메뉴다(Docs/Design/MeshEditor 11.4절 3·4 — UE
// FSkeletalMeshEditor::FillReimportMenu). 창은 약하게 잡는다: 사라졌거나 내용을 놓았으면 아무 일도
// 하지 않는다. UI 스레드 전용이다.

// 다시 읽을 것이다.
struct MeshReimportChoice {
    // All은 기본 재임포트(메시 전체)다. 나머지는 스킨 메시에만 있다.
    SkeletalMeshContent content = SkeletalMeshContent::All;
    AssetReimportMode mode = AssetReimportMode::Recorded;
    // 성공하면 따로 넣은 LOD를 모두 다시 임포트한다.
    bool withLods = false;
};

// 창의 메시가 마지막으로 읽은 내용이다(툴바 단추와 명령이 다시 읽을 것 — UE
// LastSkeletalMeshImportContentType). 정적 메시이거나 알 수 없으면 All이다.
SkeletalMeshContent LastMeshContent(const WeakPtr<MeshEditorWindow>& weak) noexcept;

// choice를 지금 시작할 수 있는지다. 매 프레임 물어도 된다.
bool CanReimportMesh(const WeakPtr<MeshEditorWindow>& weak,
                     const MeshReimportChoice& choice) noexcept;

// choice를 시작한다. 시작하지 못한 까닭은 Warning이다(시작한 뒤의 실패는 각 임포트가 창으로
// 알린다).
void ReimportMesh(const WeakPtr<MeshEditorWindow>& weak, const MeshReimportChoice& choice) noexcept;

// 스킨 메시 창의 재임포트 펼침을 채운다. 내용을 따로 읽은 적이 없으면 명령 넷과 하위 메뉴 "Reimport
// Content", 있으면 명령마다 원본 셋을 고르는 하위 메뉴다. context의 명령 목록에서 명령 글을 찾는다.
// 오류: 창이 없거나 내용을 놓음 NotReady, 명령이 없음 NotFound, 메시 읽기의 오류.
Result<void> FillSkeletalReimportMenu(ui::MenuBuilder& menu, const MenuFillContext& context,
                                      const SharedPtr<MeshEditorWindow>& window) noexcept;

} // namespace rocks::editor
