#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportDisplay;
class EditorViewportView;
class MenuRegistry;

// 숫자 칸 범위다(UE CreateCameraSpeedMenu — 끌기 [MinUISpeed, MaxUISpeed], 지수 3).
inline constexpr double EditorViewportCameraSpeedSliderMin = 0.33;
inline constexpr double EditorViewportCameraSpeedSliderMax = 32.0;
inline constexpr float EditorViewportCameraSpeedExponent = 3.0f;

// 공용 툴바 묶음이 다루는 viewport다. viewport 패널이 멤버로 두고(콤보 메뉴가 포인터로 쥔다)
// 툴바를 놓은 뒤 부순다. commands가 null이거나 명령을 넣지 않은 항목은 메뉴에서 빠진다.
struct EditorViewportToolbarTarget {
    EditorViewportView* view = nullptr;
    const ui::CommandList* commands = nullptr;
    // 숫자 칸 글자 셰이퍼다.
    SharedPtr<ui::TextShaper> shaper{};
    // View Modes 메뉴의 자기 항목 뒤에 채울 등록된 메뉴다. 기능 모듈이 여기에 항목을 더한다(예:
    // 레벨 viewport의 LevelEditor.Viewport.ViewModes). null이거나 이름이 비면 없다.
    MenuRegistry* menus = nullptr;
    StringView viewModesMenu{};
    // Show 메뉴 "Common Show Flags"의 Grid 뒤에 체크 항목으로 넣을 명령이다(그 viewport에만 있는
    // 표시 — 레벨 viewport의 Navigation). showCommands가 null이거나 묶지 않은 명령은 빠진다.
    const ui::CommandList* showCommands = nullptr;
    Span<const Guid> showFlags{};
    // 선택 — Show 메뉴의 공용 묶음 앞을 채우는 함수의 자리다. 메뉴를 열 때 비어 있으면 부르지
    // 않는다.
    const ui::MenuFill* showMenu = nullptr;
};

// viewport 툴바 오른쪽 콤보 다섯을 더한다(Docs/Design/RocksStrata 37.12절 6·48.4절 4 — UE
// UnrealEdViewportToolbar): Camera · View Modes | Show · Performance and Scalability · Settings.
// Camera와 View Modes 글은 지금 값이다(EditorViewportView::SetOnViewChanged에서 툴바를 다시
// 짓는다). 레벨 viewport와 에셋 미리보기가 같은 모양을 쓴다.
//
// allocator와 target은 툴바보다 오래 산다. 오류: view가 null InvalidArgument, 할당 실패.
//
// 사용 예(툴바 동적 묶음):
//   bar.BeginSection("Right");
//   return AppendEditorViewportToolbar(bar, allocator, panel.ToolbarTarget());
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportToolbar(ui::ToolBarBuilder& bar, Allocator& allocator,
                            const EditorViewportToolbarTarget& target) noexcept;

// 위 묶음의 앞쪽(Camera · View Modes | Show)만 더한다. 뒤쪽과의 사이에 자기 콤보를 넣는 툴바가
// 쓴다(에셋 미리보기의 LOD 메뉴 — MeshEditor 13.4절, UE도 Show와 Performance 사이다). 계약은 위와
// 같다.
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportViewCombos(ui::ToolBarBuilder& bar, Allocator& allocator,
                               const EditorViewportToolbarTarget& target) noexcept;

// View Modes와 Show만 더한다(37.20절 — 카메라가 없는 화면, UE CreatePIEViewModesSubmenu와
// CreatePIEShowSubmenu). 보기 모드 항목과 Use Defaults는 commands에 넣은 명령이다
// (MapEditorViewportDisplayCommands). View Modes 글은 지금 값이라 바뀌면 툴바를 다시 짓는다.
// display와 commands는 툴바보다 오래 산다.
//
// 사용 예(Tryout viewport 툴바의 동적 묶음):
//   bar.BeginSection("Right");
//   AppendEditorViewportDisplayCombos(bar, panel.TryoutDisplay(), *panel.TryoutCommands());
ROCKS_EDITORVIEWPORT_API void
AppendEditorViewportDisplayCombos(ui::ToolBarBuilder& bar, EditorViewportDisplay& display,
                                  const ui::CommandList& commands) noexcept;

// 뒤쪽의 Performance and Scalability만, Settings만 더한다. 둘 사이에 자기 콤보를 넣는 툴바가
// 쓴다(에셋 미리보기의 프로필 메뉴 — RocksStrata 48.10절).
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportPerformanceCombo(ui::ToolBarBuilder& bar, Allocator& allocator,
                                     const EditorViewportToolbarTarget& target) noexcept;
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportSettingsCombo(ui::ToolBarBuilder& bar, Allocator& allocator,
                                  const EditorViewportToolbarTarget& target) noexcept;

// gizmo 모드 단추 넷(Select · Translate · Rotate · Scale)을 더한다(UE 새 viewport 툴바의 Transform
// 묶음). commands는 EditorViewportGizmoModeCommands를 이은 목록이고 툴바보다 오래 산다.
//
// 사용 예(툴바 동적 묶음):
//   bar.BeginSection("Transform");
//   AppendEditorViewportGizmoModes(bar, *viewport.Commands());
ROCKS_EDITORVIEWPORT_API void
AppendEditorViewportGizmoModes(ui::ToolBarBuilder& bar, const ui::CommandList& commands) noexcept;

} // namespace rocks::editor
