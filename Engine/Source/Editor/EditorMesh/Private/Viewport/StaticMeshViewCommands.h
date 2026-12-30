#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class MenuBuilder;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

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
// 미리보기 툴바의 UV 콤보다. 메뉴는 열 때마다 그리는 LOD의 채널을 본다.
void AddStaticMeshUvCombo(ui::ToolBarBuilder& bar,
                          const SharedPtr<MeshEditorWindow>& window) noexcept;

} // namespace rocks::editor
