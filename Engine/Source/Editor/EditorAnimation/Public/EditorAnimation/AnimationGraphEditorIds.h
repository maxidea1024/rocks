#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 애니메이션 그래프 편집기의 셸 등록 이름과 탭, 명령 id다(Docs/Design/AnimationGraph 21.3절).
// 사용자 배치 파일(`AssetEditor-AnimationGraphEditor`)과 단축키 파일, 메뉴 이름이 가리키므로 바꾸지
// 않는다. 다른 모듈이 이 편집기의 툴바나 메뉴에 항목을 더할 때 쓴다.
inline constexpr StringView AnimationGraphEditorName = "AnimationGraphEditor";
inline constexpr StringView AnimationGraphEditorGraphTab = "AnimationGraphEditor.Graph";
inline constexpr StringView AnimationGraphEditorMembersTab = "AnimationGraphEditor.Members";
inline constexpr StringView AnimationGraphEditorDetailsTab = "AnimationGraphEditor.Details";
inline constexpr StringView AnimationGraphEditorFindResultsTab = "AnimationGraphEditor.FindResults";
inline constexpr StringView AnimationGraphEditorMessagesTab = "AnimationGraphEditor.Messages";
inline constexpr StringView AnimationGraphEditorViewportTab = "AnimationGraphEditor.Viewport";
inline constexpr StringView AnimationGraphEditorPreviewSceneTab =
    "AnimationGraphEditor.PreviewScene";
inline constexpr StringView AnimationGraphEditorPreviewParametersTab =
    "AnimationGraphEditor.PreviewParameters";
inline constexpr StringView AnimationGraphEditorSlotManagerTab = "AnimationGraphEditor.SlotManager";
inline constexpr StringView AnimationGraphEditorCurvesTab = "AnimationGraphEditor.Curves";
inline constexpr StringView AnimationGraphEditorPoseWatchTab = "AnimationGraphEditor.PoseWatch";
inline constexpr StringView AnimationGraphEditorSkeletonTreeTab =
    "AnimationGraphEditor.SkeletonTree";
inline constexpr StringView AnimationGraphEditorAssetBrowserTab =
    "AnimationGraphEditor.AssetBrowser";

// 명령 셋이다(부모는 GraphEditor 셋).
inline constexpr StringView AnimationGraphEditorCommandSetName = "Strata.AnimationGraphEditor";
// 명령 id 영역이다("ANIMGRED").
inline constexpr uint64 AnimationGraphEditorCommandDomain = 0x414e494d47524544ull;
// Find Results 탭을 띄우고 검색 칸에 초점을 준다(기본 Ctrl+F).
inline constexpr Guid AnimationGraphEditorFindCommand{AnimationGraphEditorCommandDomain, 1};
// 보이는 그래프의 결과 노드로 간다. 상태 기계면 입구, 조건 그래프면 조건의 결과다.
inline constexpr Guid AnimationGraphEditorHomeCommand{AnimationGraphEditorCommandDomain, 2};
inline constexpr Guid AnimationGraphEditorCurveWiresCommand{AnimationGraphEditorCommandDomain, 3};
inline constexpr Guid AnimationGraphEditorLineWiresCommand{AnimationGraphEditorCommandDomain, 4};
// 다시 검사하고, 오류가 없으면 레벨과 Tryout에 적용한다(기본 F7).
inline constexpr Guid AnimationGraphEditorCompileCommand{AnimationGraphEditorCommandDomain, 5};
// 아래는 노드 메뉴의 명령이다. 고른 노드에 한다. 기본 단축키는 없다.
inline constexpr Guid AnimationGraphEditorOpenAssetCommand{AnimationGraphEditorCommandDomain, 6};
inline constexpr Guid AnimationGraphEditorConvertToSampleClipCommand{
    AnimationGraphEditorCommandDomain, 7};
inline constexpr Guid AnimationGraphEditorConvertToPlayClipCommand{
    AnimationGraphEditorCommandDomain, 8};
inline constexpr Guid AnimationGraphEditorConvertToSampleBlendCommand{
    AnimationGraphEditorCommandDomain, 9};
inline constexpr Guid AnimationGraphEditorConvertToPlayBlendCommand{
    AnimationGraphEditorCommandDomain, 10};
inline constexpr Guid AnimationGraphEditorAddPosePinCommand{AnimationGraphEditorCommandDomain, 11};
inline constexpr Guid AnimationGraphEditorAddCurvePinCommand{AnimationGraphEditorCommandDomain, 12};
// 부르는 노드의 핀을 불린 그래프에 맞춘다.
inline constexpr Guid AnimationGraphEditorRefreshPinsCommand{AnimationGraphEditorCommandDomain, 13};
// 미리 보기의 메시를 에셋에 적는다.
inline constexpr Guid AnimationGraphEditorApplyPreviewMeshCommand{AnimationGraphEditorCommandDomain,
                                                                  14};
// 아래는 상태 기계의 노드 메뉴의 명령이다. 고른 상태나 전이 모두에 한다. 기본 단축키는 없다.
inline constexpr Guid AnimationGraphEditorCreateSelfTransitionCommand{
    AnimationGraphEditorCommandDomain, 15};
inline constexpr Guid AnimationGraphEditorReverseTransitionCommand{
    AnimationGraphEditorCommandDomain, 16};
inline constexpr Guid AnimationGraphEditorEnableTransitionCommand{AnimationGraphEditorCommandDomain,
                                                                  17};
inline constexpr Guid AnimationGraphEditorDisableTransitionCommand{
    AnimationGraphEditorCommandDomain, 18};
// Custom으로 섞는 전이의 전이 그래프로 들어간다. 없으면 만든다.
inline constexpr Guid AnimationGraphEditorEditBlendGraphCommand{AnimationGraphEditorCommandDomain,
                                                                19};
// 도는 상태 기계를 고른 상태로 바로 들어가게 한다. 문서를 바꾸지 않는다.
inline constexpr Guid AnimationGraphEditorSetActiveStateCommand{AnimationGraphEditorCommandDomain,
                                                                20};
// 노드에 실행 상태를 보일 대상을 고른다: 이 창의 미리 보기, 없음.
inline constexpr Guid AnimationGraphEditorDebugPreviewCommand{AnimationGraphEditorCommandDomain,
                                                              21};
inline constexpr Guid AnimationGraphEditorDebugNoneCommand{AnimationGraphEditorCommandDomain, 22};
// 고른 노드들의 자세를 지켜보거나 그만둔다. 문서를 바꾸지 않는다. 기본 단축키는 없다.
inline constexpr Guid AnimationGraphEditorTogglePoseWatchCommand{AnimationGraphEditorCommandDomain,
                                                                 23};
// 100부터는 미리 보기의 재생 명령이다(Private/Preview/AnimationPreviewCommands.h).

inline constexpr StringView AnimationGraphEditorToolBarName =
    "AssetEditor.AnimationGraphEditor.ToolBar";
// 툴바의 묶음이다.
inline constexpr StringView AnimationGraphEditorToolsSection = "AnimationGraphTools";
inline constexpr StringView AnimationGraphEditorGraphSection = "Graph";
inline constexpr StringView AnimationGraphEditorPreviewMeshSection = "PreviewMesh";
inline constexpr StringView AnimationGraphEditorDebugTargetSection = "DebugTarget";
// 연결선 하위 메뉴와 그 묶음이다.
inline constexpr StringView AnimationGraphEditorWiresMenuName =
    "AssetEditor.AnimationGraphEditor.ToolBar.Wires";
inline constexpr StringView AnimationGraphEditorWireShapeSection = "WireShape";

} // namespace rocks::editor
