#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <Localization/Loc.h>
#include <RenderData/ViewDesc.h>
#include <UiCore/KeyChord.h>

namespace rocks::ui {

class CommandSet;

} // namespace rocks::ui

// 편집 viewport 명령 셋 "EditorViewport"의 정의다(Docs/Design/RocksStrata 37.12절 3 — UE
// EditorViewportCommands.cpp 44–50·66–75·125행과 ToggleRealTime·FocusViewportToSelection). 글·툴팁·
// 기본 단축키는 UE와 같다(Wireframe은 brush가 없어 "Wireframe View Mode"다). 모듈이 셋을 정의해
// 등록하고, 시험이 같은 정의를 쓴다.
namespace rocks::editor {

// 단축키 표 범주다(UE "Common Viewport Commands").
inline constexpr TextLiteral EditorViewportCommandsCategoryText =
    Loc("EditorViewport.Commands.Category", "Common Viewport Commands");

// 보기 종류 명령 한 줄이다.
struct EditorViewportTypeCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
    EditorViewportType type;
};

// 보기 종류 명령 전부다(UE 정의 순서 — 메뉴 순서는 툴바가 정한다).
inline constexpr EditorViewportTypeCommand EditorViewportTypeCommands[] = {
    {EditorViewportPerspectiveCommand,
     Loc("EditorViewport.Commands.Perspective", "Perspective"),
     Loc("EditorViewport.Commands.PerspectiveToolTip", "Switches the viewport to perspective view"),
     {.key = input::Key::G, .alt = true},
     EditorViewportType::Perspective},
    {EditorViewportFrontCommand,
     Loc("EditorViewport.Commands.Front", "Front"),
     Loc("EditorViewport.Commands.FrontToolTip", "Switches the viewport to front view"),
     {.key = input::Key::H, .alt = true},
     EditorViewportType::Front},
    {EditorViewportBackCommand,
     Loc("EditorViewport.Commands.Back", "Back"),
     Loc("EditorViewport.Commands.BackToolTip", "Switches the viewport to back view"),
     {.key = input::Key::H, .shift = true, .alt = true},
     EditorViewportType::Back},
    {EditorViewportTopCommand,
     Loc("EditorViewport.Commands.Top", "Top"),
     Loc("EditorViewport.Commands.TopToolTip", "Switches the viewport to top view"),
     {.key = input::Key::J, .alt = true},
     EditorViewportType::Top},
    {EditorViewportBottomCommand,
     Loc("EditorViewport.Commands.Bottom", "Bottom"),
     Loc("EditorViewport.Commands.BottomToolTip", "Switches the viewport to bottom view"),
     {.key = input::Key::J, .shift = true, .alt = true},
     EditorViewportType::Bottom},
    {EditorViewportLeftCommand,
     Loc("EditorViewport.Commands.Left", "Left"),
     Loc("EditorViewport.Commands.LeftToolTip", "Switches the viewport to left view"),
     {.key = input::Key::K, .alt = true},
     EditorViewportType::Left},
    {EditorViewportRightCommand,
     Loc("EditorViewport.Commands.Right", "Right"),
     Loc("EditorViewport.Commands.RightToolTip", "Switches the viewport to right view"),
     {.key = input::Key::K, .shift = true, .alt = true},
     EditorViewportType::Right},
};

// 보기 모드의 묶음이다(Docs/Design/Ignis 14.19.7절). Common은 View Modes 메뉴에 바로 놓이고,
// Optimization은 하위 메뉴 "Optimization Viewmodes"에 놓인다. 뒤의 묶음은 레벨 viewport만 쓴다.
enum class EditorViewportViewModeGroup : uint8 {
    Common,
    Optimization
};

// 보기 모드 명령 한 줄이다. name은 툴바 콤보 글이다(UE 보기 모드 표시 이름).
struct EditorViewportViewModeCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
    render::RenderViewMode mode;
    TextLiteral name;
    EditorViewportViewModeGroup group = EditorViewportViewModeGroup::Common;
};

// 보기 모드 명령 전부다(UE View Modes 메뉴 순서 — 렌더러 RenderViewMode 전부).
inline constexpr EditorViewportViewModeCommand EditorViewportViewModeCommands[] = {
    {EditorViewportLitModeCommand,
     Loc("EditorViewport.Commands.LitMode", "Lit View Mode"),
     Loc("EditorViewport.Commands.LitModeToolTip", "Renders the scene with normal lighting"),
     {.key = input::Key::Digit4, .alt = true},
     render::RenderViewMode::Lit,
     Loc("EditorViewport.ViewMode.Lit", "Lit")},
    {EditorViewportUnlitModeCommand,
     Loc("EditorViewport.Commands.UnlitMode", "Unlit View Mode"),
     Loc("EditorViewport.Commands.UnlitModeToolTip", "Renders the scene with no lights"),
     {.key = input::Key::Digit3, .alt = true},
     render::RenderViewMode::Unlit,
     Loc("EditorViewport.ViewMode.Unlit", "Unlit")},
    {EditorViewportWireframeModeCommand,
     Loc("EditorViewport.Commands.WireframeMode", "Wireframe View Mode"),
     Loc("EditorViewport.Commands.WireframeModeToolTip", "Renders the scene in wireframe"),
     {.key = input::Key::Digit2, .alt = true},
     render::RenderViewMode::Wireframe,
     Loc("EditorViewport.ViewMode.Wireframe", "Wireframe")},
    {EditorViewportDetailLightingModeCommand,
     Loc("EditorViewport.Commands.DetailLightingMode", "Detail Lighting View Mode"),
     Loc("EditorViewport.Commands.DetailLightingModeToolTip",
         "Renders the scene with detailed lighting only"),
     {.key = input::Key::Digit5, .alt = true},
     render::RenderViewMode::DetailLighting,
     Loc("EditorViewport.ViewMode.DetailLighting", "Detail Lighting")},
    {EditorViewportLightingOnlyModeCommand,
     Loc("EditorViewport.Commands.LightingOnlyMode", "Lighting Only View Mode"),
     Loc("EditorViewport.Commands.LightingOnlyModeToolTip",
         "Renders the scene with lights only, no textures"),
     {.key = input::Key::Digit6, .alt = true},
     render::RenderViewMode::LightingOnly,
     Loc("EditorViewport.ViewMode.LightingOnly", "Lighting Only")},
    {EditorViewportReflectionsModeCommand,
     Loc("EditorViewport.Commands.ReflectionsMode", "Reflections View Mode"),
     Loc("EditorViewport.Commands.ReflectionsModeToolTip",
         "Renders the scene with reflections only"),
     {},
     render::RenderViewMode::Reflections,
     Loc("EditorViewport.ViewMode.Reflections", "Reflections")},
    {EditorViewportLightmapDensityModeCommand,
     Loc("EditorViewport.Commands.LightmapDensityMode", "Lightmap Density View Mode"),
     Loc("EditorViewport.Commands.LightmapDensityModeToolTip",
         "Renders the scene with lightmap density visualization"),
     {.key = input::Key::Digit0, .alt = true},
     render::RenderViewMode::LightmapDensity,
     Loc("EditorViewport.ViewMode.LightmapDensity", "Lightmap Density"),
     EditorViewportViewModeGroup::Optimization},
    {EditorViewportStationaryLightOverlapModeCommand,
     Loc("EditorViewport.Commands.StationaryLightOverlapMode",
         "Stationary Light Overlap View Mode"),
     Loc("EditorViewport.Commands.StationaryLightOverlapModeToolTip",
         "Visualizes overlap of stationary lights"),
     {},
     render::RenderViewMode::StationaryLightOverlap,
     Loc("EditorViewport.ViewMode.StationaryLightOverlap", "Stationary Light Overlap"),
     EditorViewportViewModeGroup::Optimization},
    {EditorViewportLightmapTexelsModeCommand,
     Loc("EditorViewport.Commands.LightmapTexelsMode", "Lightmap Texel State View Mode"),
     Loc("EditorViewport.Commands.LightmapTexelsModeToolTip",
         "Shows which texels of the built lightmaps are valid, invalid or empty"),
     {},
     render::RenderViewMode::LightmapTexels,
     Loc("EditorViewport.ViewMode.LightmapTexels", "Lightmap Texel State"),
     EditorViewportViewModeGroup::Optimization},
    {EditorViewportVirtualTextureResidencyModeCommand,
     Loc("EditorViewport.Commands.VirtualTextureResidencyMode",
         "Virtual Texture Residency View Mode"),
     Loc("EditorViewport.Commands.VirtualTextureResidencyModeToolTip",
         "Shows how much detail of the runtime virtual textures is still missing"),
     {},
     render::RenderViewMode::VirtualTextureResidency,
     Loc("EditorViewport.ViewMode.VirtualTextureResidency", "Virtual Texture Residency"),
     EditorViewportViewModeGroup::Optimization},
    {EditorViewportVirtualTexturePagesModeCommand,
     Loc("EditorViewport.Commands.VirtualTexturePagesMode", "Virtual Texture Pages View Mode"),
     Loc("EditorViewport.Commands.VirtualTexturePagesModeToolTip",
         "Shows the pages of the runtime virtual textures and the mip level of each page"),
     {},
     render::RenderViewMode::VirtualTexturePages,
     Loc("EditorViewport.ViewMode.VirtualTexturePages", "Virtual Texture Pages"),
     EditorViewportViewModeGroup::Optimization},
};

// Realtime 토글 글·툴팁이다(UE ToggleRealTime — Ctrl+R).
inline constexpr TextLiteral EditorViewportRealtimeLabelText =
    Loc("EditorViewport.Commands.ToggleRealTime", "Realtime");
inline constexpr TextLiteral EditorViewportRealtimeDescriptionText =
    Loc("EditorViewport.Commands.ToggleRealTimeToolTip",
        "Toggles real time rendering in this viewport");
inline constexpr ui::KeyChord EditorViewportRealtimeChord{.key = input::Key::R, .control = true};
// Frame Selected 글·툴팁이다(UE FocusViewportToSelection — F).
inline constexpr TextLiteral EditorViewportFrameSelectedLabelText =
    Loc("EditorViewport.Commands.FocusViewportToSelection", "Frame Selected");
inline constexpr TextLiteral EditorViewportFrameSelectedDescriptionText =
    Loc("EditorViewport.Commands.FocusViewportToSelectionToolTip",
        "Centers the viewport on the selected actors");
inline constexpr ui::KeyChord EditorViewportFrameSelectedChord{.key = input::Key::F};
// Grid 토글 글·툴팁이다(UE GridSF "Grid"·ShowFlagMenuCommands "Show {ShowFlagName}" — 단축키
// 없음).
inline constexpr TextLiteral EditorViewportGridLabelText =
    Loc("EditorViewport.Commands.ToggleGrid", "Grid");
inline constexpr TextLiteral EditorViewportGridDescriptionText =
    Loc("EditorViewport.Commands.ToggleGridToolTip", "Show Grid");
// 볼륨 라이트맵 표본 토글 글·툴팁이다(UE VisualizeVolumetricLightmapSF — 단축키 없음).
inline constexpr TextLiteral EditorViewportVolumeLightmapSamplesLabelText =
    Loc("EditorViewport.Commands.ToggleVolumeLightmapSamples", "Volumetric Lightmap");
inline constexpr TextLiteral EditorViewportVolumeLightmapSamplesDescriptionText =
    Loc("EditorViewport.Commands.ToggleVolumeLightmapSamplesToolTip",
        "Shows the samples of the built volumetric lightmap as spheres");
// 가상 텍스처에만 그리는 물체의 토글 글·툴팁이다(UE VirtualTexturePrimitivesSF — 단축키 없음).
inline constexpr TextLiteral EditorViewportVirtualTexturePrimitivesLabelText =
    Loc("EditorViewport.Commands.ToggleVirtualTexturePrimitives", "Virtual Texture Primitives");
inline constexpr TextLiteral EditorViewportVirtualTexturePrimitivesDescriptionText =
    Loc("EditorViewport.Commands.ToggleVirtualTexturePrimitivesToolTip",
        "Also shows the primitives that are drawn only into runtime virtual textures");
// 표시 항목을 기본값으로 돌리는 글과 툴팁이다(UE UseDefaultShowFlags — 단축키 없음).
inline constexpr TextLiteral EditorViewportUseDefaultShowFlagsLabelText =
    Loc("EditorViewport.Commands.UseDefaultShowFlags", "Use Defaults");
inline constexpr TextLiteral EditorViewportUseDefaultShowFlagsDescriptionText =
    Loc("EditorViewport.Commands.UseDefaultShowFlagsToolTip", "Resets all show flags to default");
// 노출 토글 글·툴팁이다(UE ToggleInGameExposure — 단축키 없음).
inline constexpr TextLiteral EditorViewportGameExposureLabelText =
    Loc("EditorViewport.Commands.ToggleInGameExposure", "Game Settings");
inline constexpr TextLiteral EditorViewportGameExposureDescriptionText =
    Loc("EditorViewport.Commands.ToggleInGameExposureToolTip", "If enabled, uses game settings");
// 미리보기 바닥·배경 토글 글·단축키다(UE FAdvancedPreviewSceneCommands — O·I).
inline constexpr TextLiteral EditorViewportFloorLabelText =
    Loc("EditorViewport.Commands.ToggleFloor", "Toggle Floor");
inline constexpr TextLiteral EditorViewportFloorDescriptionText =
    Loc("EditorViewport.Commands.ToggleFloorToolTip",
        "Set the visibility of the preview scene's floor.");
inline constexpr ui::KeyChord EditorViewportFloorChord{.key = input::Key::O};
inline constexpr TextLiteral EditorViewportEnvironmentLabelText =
    Loc("EditorViewport.Commands.ToggleEnvironment", "Toggle Environment");
inline constexpr TextLiteral EditorViewportEnvironmentDescriptionText =
    Loc("EditorViewport.Commands.ToggleEnvironmentToolTip",
        "Set the visibility of the preview scene's background.");
inline constexpr ui::KeyChord EditorViewportEnvironmentChord{.key = input::Key::I};
inline constexpr TextLiteral EditorViewportPostProcessingLabelText =
    Loc("EditorViewport.Commands.TogglePostProcessing", "Toggle Post Processing");
inline constexpr TextLiteral EditorViewportPostProcessingDescriptionText =
    Loc("EditorViewport.Commands.TogglePostProcessingToolTip",
        "Set whether the preview scene includes post processing.");
inline constexpr ui::KeyChord EditorViewportPostProcessingChord{.key = input::Key::P};
inline constexpr TextLiteral EditorViewportNextProfileLabelText =
    Loc("EditorViewport.Commands.NextProfile", "Next Profile");
inline constexpr TextLiteral EditorViewportNextProfileDescriptionText =
    Loc("EditorViewport.Commands.NextProfileToolTip", "Navigate to the following profile");
inline constexpr ui::KeyChord EditorViewportNextProfileChord{
    .key = input::Key::Down, .shift = true, .alt = true};
inline constexpr TextLiteral EditorViewportPreviousProfileLabelText =
    Loc("EditorViewport.Commands.PreviousProfile", "Previous Profile");
inline constexpr TextLiteral EditorViewportPreviousProfileDescriptionText =
    Loc("EditorViewport.Commands.PreviousProfileToolTip", "Navigate to the preceding profile");
inline constexpr ui::KeyChord EditorViewportPreviousProfileChord{
    .key = input::Key::Up, .shift = true, .alt = true};

// gizmo 모드 명령 줄이다(42.8절 5 — UE SelectMode·TranslateMode·RotateMode·ScaleMode, 툴바
// Transform 묶음 버튼도 이 글·툴팁을 쓴다). 순서는 열거형·툴바 순서다.
struct EditorViewportGizmoModeCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
    EditorViewportGizmoMode mode;
};

inline constexpr EditorViewportGizmoModeCommand EditorViewportGizmoModeCommands[] = {
    {EditorViewportSelectModeCommand, Loc("EditorViewport.Commands.SelectMode", "Select Mode"),
     Loc("EditorViewport.Commands.SelectModeToolTip", "Select objects"),
     ui::KeyChord{.key = input::Key::Q}, EditorViewportGizmoMode::Select},
    {EditorViewportTranslateModeCommand,
     Loc("EditorViewport.Commands.TranslateMode", "Translate Mode"),
     Loc("EditorViewport.Commands.TranslateModeToolTip", "Select and translate objects"),
     ui::KeyChord{.key = input::Key::W}, EditorViewportGizmoMode::Translate},
    {EditorViewportRotateModeCommand, Loc("EditorViewport.Commands.RotateMode", "Rotate Mode"),
     Loc("EditorViewport.Commands.RotateModeToolTip", "Select and rotate objects"),
     ui::KeyChord{.key = input::Key::E}, EditorViewportGizmoMode::Rotate},
    {EditorViewportScaleModeCommand, Loc("EditorViewport.Commands.ScaleMode", "Scale Mode"),
     Loc("EditorViewport.Commands.ScaleModeToolTip", "Select and scale objects"),
     ui::KeyChord{.key = input::Key::R}, EditorViewportGizmoMode::Scale},
};

// gizmo 모드 차례 바꿈 글·툴팁이다(UE CycleTransformGizmos — Space).
inline constexpr TextLiteral EditorViewportCycleGizmoModeLabelText = Loc(
    "EditorViewport.Commands.CycleTransformGizmos", "Cycle Between Translate, Rotate, and Scale");
inline constexpr TextLiteral EditorViewportCycleGizmoModeDescriptionText =
    Loc("EditorViewport.Commands.CycleTransformGizmosToolTip",
        "Cycles the transform gizmos between translate, rotate, and scale");
inline constexpr ui::KeyChord EditorViewportCycleGizmoModeChord{.key = input::Key::Space};
// 좌표계 차례 바꿈 글·툴팁이다(UE CycleTransformGizmoCoordSystem — Ctrl+`).
inline constexpr TextLiteral EditorViewportCycleCoordinateSystemLabelText = Loc(
    "EditorViewport.Commands.CycleTransformGizmoCoordSystem", "Cycle Transform Coordinate System");
inline constexpr TextLiteral EditorViewportCycleCoordinateSystemDescriptionText =
    Loc("EditorViewport.Commands.CycleTransformGizmoCoordSystemToolTip",
        "Cycles the transform gizmo coordinate systems between world, local, and parent space");
inline constexpr ui::KeyChord EditorViewportCycleCoordinateSystemChord{.key = input::Key::Grave,
                                                                       .control = true};

// 좌표계 고르기 명령 줄이다(42.8절 9 — UE RelativeCoordinateSystem_*, 단축키 없음). 순서는
// 열거형·메뉴·순환 순서다.
struct EditorViewportGizmoSpaceCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    EditorViewportGizmoSpace space;
};

inline constexpr EditorViewportGizmoSpaceCommand EditorViewportGizmoSpaceCommands[] = {
    {EditorViewportWorldSpaceCommand,
     Loc("EditorViewport.Commands.RelativeCoordinateSystemWorld", "World Space"),
     Loc("EditorViewport.Commands.RelativeCoordinateSystemWorldToolTip",
         "Move and rotate objects relative to the cardinal world axes"),
     EditorViewportGizmoSpace::World},
    {EditorViewportLocalSpaceCommand,
     Loc("EditorViewport.Commands.RelativeCoordinateSystemLocal", "Local Space"),
     Loc("EditorViewport.Commands.RelativeCoordinateSystemLocalToolTip",
         "Move and rotate objects relative to the object's local axes"),
     EditorViewportGizmoSpace::Local},
    {EditorViewportParentSpaceCommand,
     Loc("EditorViewport.Commands.RelativeCoordinateSystemParent", "Parent Space"),
     Loc("EditorViewport.Commands.RelativeCoordinateSystemParentToolTip",
         "Move and rotate objects relative to the parent's axes"),
     EditorViewportGizmoSpace::Parent},
};

// 스냅 명령 줄이다(42.11절 3). 글과 기본 단축키는 UE와 같다.
struct EditorViewportSnapCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
};

inline constexpr EditorViewportSnapCommand EditorViewportSnapCommands[] = {
    {EditorViewportLocationGridSnapCommand,
     Loc("EditorViewport.Commands.LocationGridSnap", "Grid Snap"),
     Loc("EditorViewport.Commands.LocationGridSnapToolTip",
         "Toggle whether objects snap to a grid when you move them.\nUse the submenu to choose the "
         "grid size."),
     ui::KeyChord{}},
    {EditorViewportRotationGridSnapCommand,
     Loc("EditorViewport.Commands.RotationGridSnap", "Rotation Snap"),
     Loc("EditorViewport.Commands.RotationGridSnapToolTip",
         "Toggle whether objects snap to preset angles when you rotate them.\nUse the submenu to "
         "choose the angle increment."),
     ui::KeyChord{}},
    {EditorViewportScaleGridSnapCommand, Loc("EditorViewport.Commands.ScaleGridSnap", "Scale Snap"),
     Loc("EditorViewport.Commands.ScaleGridSnapToolTip",
         "Toggle whether objects resize by a preset ratio when you scale them.\nUse the submenu to "
         "choose the scaling increment."),
     ui::KeyChord{}},
    {EditorViewportCurrentSnapToggleCommand,
     Loc("EditorViewport.Commands.ToggleCurrentTRSSnap", "Toggle Current TRS Snap"),
     Loc("EditorViewport.Commands.ToggleCurrentTRSSnapToolTip",
         "Temporarily enables or disables snapping for the current transform mode while held; "
         "quick-press to toggle permanently."),
     ui::KeyChord{.key = input::Key::X}},
    {EditorViewportSurfaceSnappingCommand,
     Loc("EditorViewport.Commands.SurfaceSnapping", "Surface Snapping"),
     Loc("EditorViewport.Commands.SurfaceSnappingToolTip",
         "Toggle whether objects snap to surfaces when you drag them.\nUse the submenu to set up "
         "the snapping behavior."),
     ui::KeyChord{.key = input::Key::Z}},
    {EditorViewportRotateToSurfaceNormalCommand,
     Loc("EditorViewport.Commands.RotateToSurfaceNormal", "Rotate to Surface Normal"),
     Loc("EditorViewport.Commands.RotateToSurfaceNormalToolTip",
         "If enabled, actors rotation will match that of their snapping surface"),
     ui::KeyChord{}},
    {EditorViewportVertexSnapHoldCommand,
     Loc("EditorViewport.Commands.HoldToEnableVertexSnapping", "Hold to Enable Vertex Snapping"),
     Loc("EditorViewport.Commands.HoldToEnableVertexSnappingToolTip",
         "When the key binding is pressed and held vertex snapping will be enabled"),
     ui::KeyChord{.key = input::Key::V}},
    {EditorViewportDecrementLocationGridCommand,
     Loc("EditorViewport.Commands.DecrementPositionGridSize", "Grid Size (Position): Decrement"),
     Loc("EditorViewport.Commands.DecrementPositionGridSizeToolTip",
         "Decreases the position grid size setting by one"),
     ui::KeyChord{.key = input::Key::LeftBracket}},
    {EditorViewportIncrementLocationGridCommand,
     Loc("EditorViewport.Commands.IncrementPositionGridSize", "Grid Size (Position): Increment"),
     Loc("EditorViewport.Commands.IncrementPositionGridSizeToolTip",
         "Increases the position grid size setting by one"),
     ui::KeyChord{.key = input::Key::RightBracket}},
    {EditorViewportDecrementRotationGridCommand,
     Loc("EditorViewport.Commands.DecrementRotationGridSize", "Grid Size (Rotation): Decrement"),
     Loc("EditorViewport.Commands.DecrementRotationGridSizeToolTip",
         "Decreases the rotation grid size setting by one"),
     ui::KeyChord{.key = input::Key::LeftBracket, .shift = true}},
    {EditorViewportIncrementRotationGridCommand,
     Loc("EditorViewport.Commands.IncrementRotationGridSize", "Grid Size (Rotation): Increment"),
     Loc("EditorViewport.Commands.IncrementRotationGridSizeToolTip",
         "Increases the rotation grid size setting by one"),
     ui::KeyChord{.key = input::Key::RightBracket, .shift = true}},
    {EditorViewportActorSnappingCommand,
     Loc("EditorViewport.Commands.EnableActorSnap", "Actor Snapping"),
     Loc("EditorViewport.Commands.EnableActorSnapToolTip",
         "If enabled, actors will snap to the location of other actors when they are within "
         "distance"),
     ui::KeyChord{.key = input::Key::K, .shift = true, .control = true}},
    {EditorViewportSocketSnappingCommand,
     Loc("EditorViewport.Commands.ToggleSocketSnapping", "Socket"),
     Loc("EditorViewport.Commands.ToggleSocketSnappingToolTip",
         "Enables or disables snapping to sockets"),
     ui::KeyChord{}},
    {EditorViewportVertexSnappingCommand,
     Loc("EditorViewport.Commands.EnableVertexSnap", "Vertex Snapping"),
     Loc("EditorViewport.Commands.EnableVertexSnapToolTip",
         "If enabled, actors will snap to the location of the nearest vertex on another actor in "
         "the direction of movement"),
     ui::KeyChord{}},
};

// 명령 수다(보기 종류 일곱 + 보기 모드 아홉 + Realtime + Frame Selected + Grid + 표시 항목 되돌리기
// + 볼륨 표본 + 노출 + gizmo 모드 넷 + 모드 차례 + 좌표계 차례 + 좌표계 셋 + 미리보기
// 바닥·배경·후처리와 앞뒤 프로필 + 스냅 열넷).
inline constexpr uint32 EditorViewportCommandCount = 53;

// set에 위의 명령을 모두 정의한다(이미 정의된 id는 그대로 — 모듈을 다시 시작해도 같은 정의). 오류는
// ui::CommandSet::Add의 것이다.
//
// 사용 예:
//   ui::CommandSet set(allocator);
//   if (auto defined = DefineEditorViewportCommands(set); !defined) { return defined; }
ROCKS_EDITORVIEWPORT_API Result<void> DefineEditorViewportCommands(ui::CommandSet& set) noexcept;

// 보기 종류의 명령 줄이다(툴바 Camera 콤보 글 — UE GetCameraSubmenuLabelFromViewportType).
ROCKS_EDITORVIEWPORT_API const EditorViewportTypeCommand&
EditorViewportTypeCommandOf(EditorViewportType type) noexcept;
// 보기 모드의 명령 줄이다(툴바 View Modes 콤보 글).
ROCKS_EDITORVIEWPORT_API const EditorViewportViewModeCommand&
EditorViewportViewModeCommandOf(render::RenderViewMode mode) noexcept;

} // namespace rocks::editor
