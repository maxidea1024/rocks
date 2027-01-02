#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class MeshEditorRegistration;
class MeshEditorWindow;

// 정적 메시 viewport의 보기 명령과 메뉴다(Docs/Design/MeshEditor 16.6절 1·8 — UE
// FStaticMeshEditorCommands·StaticMeshEditorViewportToolbarSections).
//
// 사용 예(정적 메시 편집기의 명령 짓기):
//   (void)DefineStaticMeshViewCommands(set, category);
//   (void)MapStaticMeshViewCommands(list, set, window);
//   FillStaticMeshShowMenu(menu, list);        // Show 메뉴를 열 때

// 보기 명령을 셋에 더한다(이미 있으면 그대로다). 오류: 셋의 오류.
Result<void> DefineStaticMeshViewCommands(ui::CommandSet& set, TextLiteral category) noexcept;
// 명령을 창의 보기 값에 잇는다. set은 목록이 살아 있는 동안 함께 산다. 오류: 할당 실패.
Result<void> MapStaticMeshViewCommands(ui::CommandList& list, const SharedPtr<ui::CommandSet>& set,
                                       const WeakPtr<MeshEditorWindow>& window) noexcept;
// Show 메뉴의 "Mesh Components" 묶음이다.
void FillStaticMeshShowMenu(ui::MenuBuilder& menu, const ui::CommandList& commands) noexcept;
// 툴바의 UV 메뉴를 채운다: None, 그리는 LOD의 채널마다 하나, Remove Selected. 내용을 놓은 창이면
// 비워 둔다.
Result<void> FillStaticMeshUvMenu(ui::MenuBuilder& menu,
                                  const WeakPtr<MeshEditorWindow>& window) noexcept;
// UV 메뉴를 만들고 툴바의 Command 묶음에 건다(묶음이 먼저 있어야 한다 —
// RegisterMeshCollisionMenus). 메뉴는 열 때마다 windows에서 그 창을 찾아 채운다(windows는 토큰보다
// 오래 산다). 오류: 메뉴 등록부의 오류.
Result<void> RegisterStaticMeshUvMenu(MenuRegistry& menus, const MenuOwnerToken& owner,
                                      const MeshEditorRegistration& windows) noexcept;

} // namespace rocks::editor
