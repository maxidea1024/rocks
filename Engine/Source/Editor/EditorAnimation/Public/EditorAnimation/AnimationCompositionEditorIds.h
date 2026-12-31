#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 컴포지션 편집기의 셸 등록 이름과 탭, 명령 id다(Docs/Design/AnimationComposition 13.14절). 사용자
// 배치 파일(`AssetEditor-AnimationCompositionEditor`)과 단축키 파일, 메뉴 이름이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바나 메뉴에 항목을 더할 때 쓴다.
inline constexpr StringView AnimationCompositionEditorName = "AnimationCompositionEditor";
inline constexpr StringView AnimationCompositionTimelineTab = "AnimationCompositionEditor.Timeline";
inline constexpr StringView AnimationCompositionSkeletonTreeTab =
    "AnimationCompositionEditor.SkeletonTree";
inline constexpr StringView AnimationCompositionAssetDetailsTab =
    "AnimationCompositionEditor.AssetDetails";
inline constexpr StringView AnimationCompositionDetailsTab = "AnimationCompositionEditor.Details";
inline constexpr StringView AnimationCompositionAssetBrowserTab =
    "AnimationCompositionEditor.AssetBrowser";
inline constexpr StringView AnimationCompositionViewportTab = "AnimationCompositionEditor.Viewport";
inline constexpr StringView AnimationCompositionPreviewSceneTab =
    "AnimationCompositionEditor.PreviewScene";
inline constexpr StringView AnimationCompositionSectionsTab = "AnimationCompositionEditor.Sections";
inline constexpr StringView AnimationCompositionCurveEditorTab =
    "AnimationCompositionEditor.CurveEditor";
inline constexpr StringView AnimationCompositionSlotManagerTab =
    "AnimationCompositionEditor.SlotManager";

// 명령 셋이다(부모는 공용 편집 셋).
inline constexpr StringView AnimationCompositionEditorCommandSetName =
    "Strata.AnimationCompositionEditor";
// 명령 id 영역이다("ANIMCOMP").
inline constexpr uint64 AnimationCompositionEditorCommandDomain = 0x414e494d434f4d50ull;
// 고른 항목이나 전체가 보이게 맞춘다.
inline constexpr Guid AnimationCompositionZoomToFitCommand{AnimationCompositionEditorCommandDomain,
                                                           1};
// 미리 보기의 메시를 에셋에 적는다.
inline constexpr Guid AnimationCompositionApplyPreviewMeshCommand{
    AnimationCompositionEditorCommandDomain, 2};
// 100부터는 미리 보기의 재생 명령이다(Private/Preview/AnimationPreviewCommands.h).

// 툴바와 그 묶음이다.
inline constexpr StringView AnimationCompositionEditorToolBarName =
    "AssetEditor.AnimationCompositionEditor.ToolBar";
inline constexpr StringView AnimationCompositionPreviewMeshSection = "PreviewMesh";
inline constexpr StringView AnimationCompositionStatusSection = "CompositionStatus";

} // namespace rocks::editor
