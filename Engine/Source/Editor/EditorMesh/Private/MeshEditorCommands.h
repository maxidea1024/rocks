#pragma once

#include "MeshEditorWindow.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

class MenuRegistry;
class MeshEditorRegistration;

// 메시 편집기의 명령과 툴바다(Docs/Design/MeshEditor 10.13절 7 — UE FStaticMeshEditorCommands·
// FSkeletalMeshEditorCommands와 두 편집기의 툴바 "Mesh" 묶음). 글과 도움말은 두 편집기가 같고 명령
// id와 메뉴 이름만 다르다. UI 스레드 전용이다.

// kind의 명령을 set에 더한다(이미 있는 것은 건너뛴다 — 모듈 재시작). 오류: 명령 셋의 오류.
Result<void> DefineMeshEditorCommands(MeshEditorKind kind, ui::CommandSet& set) noexcept;

// 두 편집기의 툴바 묶음과 펼침 메뉴, 미리보기 툴바의 LOD 묶음(MeshPreviewToolBar)을 등록한다. 스킨
// 메시의 펼침은 열 때마다 windows에서 그 창을 찾아 채운다(windows는 돌려준 토큰보다 오래 산다).
// 오류: 메뉴 등록부의 오류(더한 것은 토큰과 함께 빠진다).
Result<MenuOwnerToken> RegisterMeshEditorToolBars(MenuRegistry& menus, const ModuleLease& lease,
                                                  const MeshEditorRegistration& windows) noexcept;

// 창 하나의 명령 목록이다. window는 약하게 잡는다 — 내용을 놓은 뒤에는 모두 꺼진다. set은 목록과
// 함께 산다. 오류: 빈 set·window InvalidArgument, 할당 실패, 목록의 오류.
//
// 사용 예(창 공장):
//   auto commands = MakeMeshEditorCommandList(allocator, kind, set, *args.bindings, window);
//   content.commands = Move(commands.Value());
Result<SharedPtr<ui::CommandList>>
MakeMeshEditorCommandList(Allocator& allocator, MeshEditorKind kind, SharedPtr<ui::CommandSet> set,
                          const ui::BindingManager& bindings,
                          const SharedPtr<MeshEditorWindow>& window) noexcept;

} // namespace rocks::editor
