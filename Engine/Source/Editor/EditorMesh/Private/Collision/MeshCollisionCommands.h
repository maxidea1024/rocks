#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class MeshEditorRegistration;
class MeshEditorWindow;

// 정적 메시 편집기의 충돌 명령과 Collision 메뉴다(Docs/Design/MeshEditor 16.4절 3–5 — UE
// FStaticMeshEditor::ExtendMenu·ExtendToolBar). 메시 편집기의 명령·툴바 등록(MeshEditorCommands)이
// 부른다. UI 스레드 전용이다.

// 명령을 set에 더한다(이미 있는 것은 건너뛴다). 오류: 명령 셋의 오류.
Result<void> DefineMeshCollisionCommands(ui::CommandSet& set, TextLiteral category) noexcept;

// 명령을 window의 충돌 도구에 잇는다. set은 목록과 함께 산다. 오류: 목록의 오류.
Result<void> MapMeshCollisionCommands(ui::CommandList& list, const SharedPtr<ui::CommandSet>& set,
                                      const WeakPtr<MeshEditorWindow>& window) noexcept;

// Collision 메뉴의 한 묶음을 채운다: toolRows가 거짓이면 형상을 고치는 명령, 참이면 나누기·다른
// 메시·소스 파일이다. 켜짐은 메뉴가 항목을 만들 때 한 번 묻는다.
void FillMeshCollisionMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                           bool toolRows) noexcept;

// Collision 메뉴를 만들고 메뉴 막대의 Asset 뒤와 툴바에 건다. Asset 메뉴에는 Find Source를 더한다.
// 메뉴는 열 때마다 windows에서 그 창을
// 찾아 채운다(windows는 토큰보다 오래 산다). 오류: 메뉴 등록부의 오류.
Result<void> RegisterMeshCollisionMenus(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const MeshEditorRegistration& windows) noexcept;

} // namespace rocks::editor
