#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MeshEditorWindow;

// 스킨 메시 viewport의 본 보기 명령과 메뉴다(Docs/Design/MeshEditor 17.5절 10 — UE
// FAnimViewportShowCommands·SAnimationEditorViewport).
//
// 사용 예(스킨 메시 편집기의 명령 짓기):
//   (void)DefineSkeletalMeshViewCommands(set, category);
//   (void)MapSkeletalMeshViewCommands(list, set, window, allocator);
//   return FillSkeletalMeshShowMenu(menu, list, window, allocator);   // Show 메뉴를 열 때
//
// 명령과 메뉴의 내용은 애니메이션 미리 보기와 함께 쓰는 SkeletonView/SkeletonViewCommands.h의
// 것이다.

// 보기 명령을 셋에 더한다(이미 있으면 그대로다). 오류: 셋의 오류.
Result<void> DefineSkeletalMeshViewCommands(ui::CommandSet& set, TextLiteral category) noexcept;
// 명령을 창의 보기 도구에 잇는다. set은 목록이 살아 있는 동안 함께 산다. 오류: 할당 실패.
Result<void> MapSkeletalMeshViewCommands(ui::CommandList& list,
                                         const SharedPtr<ui::CommandSet>& set,
                                         const WeakPtr<MeshEditorWindow>& window,
                                         Allocator& allocator) noexcept;
// Show 메뉴의 "Skeletal Mesh" 묶음이다. commands와 창은 메뉴가 닫힐 때까지 산다. 오류: 할당 실패.
Result<void> FillSkeletalMeshShowMenu(ui::MenuBuilder& menu,
                                      const SharedPtr<ui::CommandList>& commands,
                                      const WeakPtr<MeshEditorWindow>& window,
                                      Allocator& allocator) noexcept;

} // namespace rocks::editor
