#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

// 편집 viewport 명령 셋의 이름과 명령 id다(Docs/Design/RocksStrata 37.12절 3 — UE
// FEditorViewportCommands, binding context "EditorViewport"). EditorViewport 모듈이 셋을 정의해 셸
// 명령 등록부에 올리고, viewport를 쓰는 쪽(레벨 viewport 패널 등)이 자기 명령 목록에 동작을
// 묶는다.
namespace rocks::editor {

// EditorViewport 모듈 이름이다(호스트 기능 모듈 목록).
inline constexpr StringView EditorViewportModuleName = "EditorViewport";
// 명령 셋 이름이다(UE binding context "EditorViewport"). 부모는 Strata.Generic이다.
inline constexpr StringView EditorViewportCommandSetName = "EditorViewport";
// 명령 id 영역이다("EDVIEWPT" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 EditorViewportCommandDomain = 0x4544564945575054ull;

// 보기 종류다(UE Perspective·Front·Back·Top·Bottom·Left·Right).
inline constexpr Guid EditorViewportPerspectiveCommand{EditorViewportCommandDomain, 1};
inline constexpr Guid EditorViewportFrontCommand{EditorViewportCommandDomain, 2};
inline constexpr Guid EditorViewportBackCommand{EditorViewportCommandDomain, 3};
inline constexpr Guid EditorViewportTopCommand{EditorViewportCommandDomain, 4};
inline constexpr Guid EditorViewportBottomCommand{EditorViewportCommandDomain, 5};
inline constexpr Guid EditorViewportLeftCommand{EditorViewportCommandDomain, 6};
inline constexpr Guid EditorViewportRightCommand{EditorViewportCommandDomain, 7};
// 보기 모드다(UE LitMode·UnlitMode·WireframeMode·DetailLightingMode·LightingOnlyMode·
// ReflectionOverrideMode).
inline constexpr Guid EditorViewportLitModeCommand{EditorViewportCommandDomain, 8};
inline constexpr Guid EditorViewportUnlitModeCommand{EditorViewportCommandDomain, 9};
inline constexpr Guid EditorViewportWireframeModeCommand{EditorViewportCommandDomain, 10};
inline constexpr Guid EditorViewportDetailLightingModeCommand{EditorViewportCommandDomain, 11};
inline constexpr Guid EditorViewportLightingOnlyModeCommand{EditorViewportCommandDomain, 12};
inline constexpr Guid EditorViewportReflectionsModeCommand{EditorViewportCommandDomain, 13};
// Realtime 토글이다(UE ToggleRealTime).
inline constexpr Guid EditorViewportToggleRealtimeCommand{EditorViewportCommandDomain, 14};
// 고른 것에 카메라를 맞춘다(UE FocusViewportToSelection).
inline constexpr Guid EditorViewportFrameSelectedCommand{EditorViewportCommandDomain, 15};
// 바닥 격자 토글이다(UE Show > Grid show flag — 37.14절 5).
inline constexpr Guid EditorViewportToggleGridCommand{EditorViewportCommandDomain, 16};
// gizmo 모드·좌표계다(Docs/Design/RocksStrata 42.8절 5 — UE TranslateMode·RotateMode·ScaleMode·
// CycleTransformGizmos·CycleTransformGizmoCoordSystem).
inline constexpr Guid EditorViewportTranslateModeCommand{EditorViewportCommandDomain, 17};
inline constexpr Guid EditorViewportRotateModeCommand{EditorViewportCommandDomain, 18};
inline constexpr Guid EditorViewportScaleModeCommand{EditorViewportCommandDomain, 19};
inline constexpr Guid EditorViewportCycleGizmoModeCommand{EditorViewportCommandDomain, 20};
inline constexpr Guid EditorViewportCycleCoordinateSystemCommand{EditorViewportCommandDomain, 21};
// Select 모드다(42.8절 5 개정 9 — UE SelectMode, gizmo 없음).
inline constexpr Guid EditorViewportSelectModeCommand{EditorViewportCommandDomain, 22};
// 노출을 게임 설정에 맡기는 토글이다(UE ToggleInGameExposure — 끄면 EV100 고정).
inline constexpr Guid EditorViewportToggleGameExposureCommand{EditorViewportCommandDomain, 23};
// 좌표계 고르기다(42.8절 9 — UE RelativeCoordinateSystem_World·_Local·_Parent).
inline constexpr Guid EditorViewportWorldSpaceCommand{EditorViewportCommandDomain, 24};
inline constexpr Guid EditorViewportLocalSpaceCommand{EditorViewportCommandDomain, 25};
inline constexpr Guid EditorViewportParentSpaceCommand{EditorViewportCommandDomain, 26};
// 에셋 미리보기의 바닥·배경 토글이다(48.4절 4 — UE FAdvancedPreviewSceneCommands ToggleFloor·
// ToggleEnvironment). 미리보기 viewport만 동작을 넣는다.
inline constexpr Guid EditorViewportToggleFloorCommand{EditorViewportCommandDomain, 27};
inline constexpr Guid EditorViewportToggleEnvironmentCommand{EditorViewportCommandDomain, 28};
// 에셋 미리보기의 후처리 토글과 프로필 넘기기다(48.10절 — UE TogglePostProcessing·NextProfile·
// PreviousProfile). 미리보기 viewport만 동작을 넣는다.
inline constexpr Guid EditorViewportTogglePostProcessingCommand{EditorViewportCommandDomain, 29};
inline constexpr Guid EditorViewportNextProfileCommand{EditorViewportCommandDomain, 30};
inline constexpr Guid EditorViewportPreviousProfileCommand{EditorViewportCommandDomain, 31};
// 표시 항목을 기본값으로 돌린다(37.20절 — UE LevelViewport UseDefaultShowFlags).
inline constexpr Guid EditorViewportUseDefaultShowFlagsCommand{EditorViewportCommandDomain, 32};
// 구운 조명의 명령은 40부터다(33–39는 비워 둔다).
// 라이트맵 밀도 보기 모드다(Docs/Design/Ignis 14.19.7절 — UE LightmapDensityMode).
inline constexpr Guid EditorViewportLightmapDensityModeCommand{EditorViewportCommandDomain, 40};
// Stationary 광원의 겹침 보기 모드다(Docs/Design/Ignis 14.19.7절 — UE StationaryLightOverlapMode).
inline constexpr Guid EditorViewportStationaryLightOverlapModeCommand{EditorViewportCommandDomain,
                                                                      41};
// 구운 라이트맵의 texel 상태 보기 모드다(Docs/Design/Ignis 14.19.7절 — Rocks가 더한 것).
inline constexpr Guid EditorViewportLightmapTexelsModeCommand{EditorViewportCommandDomain, 42};
// 볼륨 라이트맵 표본의 표시 토글이다(Docs/Design/Ignis 14.19.7절 — UE Show > Visualize >
// Volumetric Lightmap).
inline constexpr Guid EditorViewportToggleVolumeLightmapSamplesCommand{EditorViewportCommandDomain,
                                                                       43};
// 가상 텍스처의 보기 모드 둘과, 가상 텍스처에만 그리는 물체의 표시
// 토글이다(Docs/Design/VirtualTexture 9.1.5절 — 토글은 UE Show > Developer > Virtual Texture
// Primitives).
inline constexpr Guid EditorViewportVirtualTextureResidencyModeCommand{EditorViewportCommandDomain,
                                                                       44};
inline constexpr Guid EditorViewportVirtualTexturePagesModeCommand{EditorViewportCommandDomain, 45};
inline constexpr Guid EditorViewportToggleVirtualTexturePrimitivesCommand{
    EditorViewportCommandDomain, 46};
// 스냅이다(Docs/Design/RocksStrata 42.11절 3 — UE LocationGridSnap·RotationGridSnap·ScaleGridSnap·
// ToggleCurrentTRSSnap·SurfaceSnapping·RotateToSurfaceNormal, 격자 한 칸 줄이기·키우기,
// EnableActorSnap, ToggleSocketSnapping, HoldToEnableVertexSnapping, EnableVertexSnap).
// CurrentSnapToggle, SurfaceSnapping, VertexSnapHold의 키는 EditorViewportSnapKeys가 받는다.
inline constexpr Guid EditorViewportLocationGridSnapCommand{EditorViewportCommandDomain, 47};
inline constexpr Guid EditorViewportRotationGridSnapCommand{EditorViewportCommandDomain, 48};
inline constexpr Guid EditorViewportScaleGridSnapCommand{EditorViewportCommandDomain, 49};
inline constexpr Guid EditorViewportCurrentSnapToggleCommand{EditorViewportCommandDomain, 50};
inline constexpr Guid EditorViewportSurfaceSnappingCommand{EditorViewportCommandDomain, 51};
inline constexpr Guid EditorViewportRotateToSurfaceNormalCommand{EditorViewportCommandDomain, 52};
inline constexpr Guid EditorViewportVertexSnapHoldCommand{EditorViewportCommandDomain, 53};
inline constexpr Guid EditorViewportDecrementLocationGridCommand{EditorViewportCommandDomain, 54};
inline constexpr Guid EditorViewportIncrementLocationGridCommand{EditorViewportCommandDomain, 55};
inline constexpr Guid EditorViewportDecrementRotationGridCommand{EditorViewportCommandDomain, 56};
inline constexpr Guid EditorViewportIncrementRotationGridCommand{EditorViewportCommandDomain, 57};
inline constexpr Guid EditorViewportActorSnappingCommand{EditorViewportCommandDomain, 58};
inline constexpr Guid EditorViewportSocketSnappingCommand{EditorViewportCommandDomain, 59};
inline constexpr Guid EditorViewportVertexSnappingCommand{EditorViewportCommandDomain, 60};

} // namespace rocks::editor
