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
class EditorViewportSnapping;
class EditorViewportView;
class MenuRegistry;

// 숫자 칸 범위다(UE CreateCameraSpeedMenu — 끌기 [MinUISpeed, MaxUISpeed], 지수 3).
inline constexpr double EditorViewportCameraSpeedSliderMin = 0.33;
inline constexpr double EditorViewportCameraSpeedSliderMax = 32.0;
inline constexpr float EditorViewportCameraSpeedExponent = 3.0f;

// 툴바가 좁아질 때 오래 남는 차례다(UE ResizeParams.ClippingPriority). 높을수록 오래 남는다.
// 미리 보기 장면 콤보(UE CreatePreviewProfileSubmenu)가 가장 오래 남는다.
inline constexpr int32 EditorViewportPreviewScenePriority = 1100;
inline constexpr int32 EditorViewportTransformPriority = 1000;
inline constexpr int32 EditorViewportSettingsPriority = 1000;
inline constexpr int32 EditorViewportSnappingPriority = 900;
inline constexpr int32 EditorViewportMenuPriority = 800;
// 펼친 단추 뒤의 빈칸은 먼저 없앤다.
inline constexpr int32 EditorViewportSpacerPriority = -100;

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
    // 선택 — 스냅과 기즈모 크기다. 기즈모가 있는 viewport만 준다.
    EditorViewportSnapping* snapping = nullptr;
    // 카메라 속도와 Frame Selected를 "Camera Movement" 하위 메뉴에 묶는다(UE 레벨 viewport
    // CreateCameraMovementSubmenu). 에셋 미리 보기는 Movement 묶음에 바로 둔다.
    bool cameraMovementMenu = false;
};

// viewport 툴바 오른쪽 콤보 다섯을 더한다(Docs/Design/RocksStrata 37.12절 6·44.4.7절·48.4절 4 — UE
// UnrealEdViewportToolbar): Camera · View Modes · Show · Performance and Scalability · Settings.
// Camera와 View Modes 글은 지금 값이다(EditorViewportView::SetOnViewChanged에서 툴바를 다시
// 짓는다). Camera 뒤에는 카메라 속도가, Performance 뒤에는 실시간이 꺼졌다는 경고가 펼쳐진다.
// 레벨 viewport와 에셋 미리보기가 같은 모양을 쓴다. 툴바 스타일은 ui::ViewportToolBarStyleName이다.
// 오른쪽에 붙이려면 먼저 bar.AddStretch()를 부른다.
//
// allocator와 target은 툴바보다 오래 산다. 오류: view가 null InvalidArgument, 할당 실패.
//
// 사용 예(툴바 동적 묶음):
//   bar.BeginSection("Right", false);
//   bar.AddStretch();
//   return AppendEditorViewportToolbar(bar, allocator, panel.ToolbarTarget());
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportToolbar(ui::ToolBarBuilder& bar, Allocator& allocator,
                            const EditorViewportToolbarTarget& target) noexcept;

// 위 묶음의 앞쪽(Camera · View Modes · Show)만 더한다. 뒤쪽과의 사이에 자기 콤보를 넣는 툴바가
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
//   bar.BeginSection("Right", false);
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

// Transform 묶음을 더한다(Docs/Design/RocksStrata 44.4.7절 — UE CreateTransformsSubmenu). 아이콘만
// 있는 Transform 콤보가 먼저 서고, 그 메뉴의 단추들(Select · Translate · Rotate · Scale | 좌표계)이
// 바로 뒤에 펼쳐진다. 좁아지면 펼친 단추가 먼저 사라지고 콤보가 남는다. target.commands는
// EditorViewportGizmoModeCommands를 이은 목록이다. EditorViewportCycleCoordinateSystemCommand를
// 잇지 않았으면 좌표계가 없다. target.snapping이 있으면
// 메뉴 끝에 "Gizmo" 묶음(기즈모 크기, 축 비 지키기)이 온다. allocator와 target은 툴바보다 오래
// 산다. target.commands가 null이면 아무것도 더하지 않는다.
//
// 사용 예(툴바 동적 묶음):
//   bar.BeginSection("Transform", false);
//   AppendEditorViewportTransform(bar, allocator, viewport.ToolbarTarget());
//   AppendEditorViewportSnapping(bar, allocator, viewport.ToolbarTarget());
ROCKS_EDITORVIEWPORT_API void
AppendEditorViewportTransform(ui::ToolBarBuilder& bar, Allocator& allocator,
                              const EditorViewportToolbarTarget& target) noexcept;

// Snapping 묶음을 더한다(Docs/Design/RocksStrata 42.11절 2 — UE CreateSnappingSubmenu). 아이콘만
// 있는 Snapping 콤보 뒤에 Surface · Location · Rotation · Scale이 펼쳐진다: 왼쪽은 켜고 끄기,
// 오른쪽은 지금 값이고 누르면 값을 고른다. Actor 스냅을 이은 viewport는 메뉴에 그 항목이 더 있다.
// 계약은 위와 같다. target.snapping이 null이거나 스냅 명령을 잇지 않았으면 아무것도 더하지 않는다.
ROCKS_EDITORVIEWPORT_API void
AppendEditorViewportSnapping(ui::ToolBarBuilder& bar, Allocator& allocator,
                             const EditorViewportToolbarTarget& target) noexcept;

} // namespace rocks::editor
