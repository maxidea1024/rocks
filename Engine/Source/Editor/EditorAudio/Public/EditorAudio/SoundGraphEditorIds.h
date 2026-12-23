#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// SoundGraph 편집기의 셸 등록 이름과 탭·명령 id다(Docs/Design/AudioSystem 3.60a.4절). 사용자 배치
// 파일과 단축키 파일이 가리키므로 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바·메뉴에 항목을 더할
// 때 쓴다.
//
// 셸은 에셋 타입마다 편집기 이름 하나를 받는다. 그래서 SoundGraph와 SoundGraphPatch의 이름이
// 다르고, 창 내용과 명령 셋은 같다.
inline constexpr StringView SoundGraphEditorName = "SoundGraphEditor";
inline constexpr StringView SoundGraphPatchEditorName = "SoundGraphPatchEditor";
inline constexpr StringView SoundGraphEditorMembersTab = "SoundGraphEditor.Members";
inline constexpr StringView SoundGraphEditorDetailsTab = "SoundGraphEditor.Details";
inline constexpr StringView SoundGraphEditorGraphTab = "SoundGraphEditor.Graph";
// SoundGraph 창에만 있다(Patch는 재생하지 않는다).
inline constexpr StringView SoundGraphEditorAnalyzersTab = "SoundGraphEditor.Analyzers";

// 명령 셋이다(부모는 GraphEditor 셋). Patch 창의 명령 목록에는 재생 명령 셋이 없다.
inline constexpr StringView SoundGraphEditorCommandSetName = "Strata.SoundGraphEditor";
// 명령 id 영역이다("SOUNDGED").
inline constexpr uint64 SoundGraphEditorCommandDomain = 0x534f554e44474544ull;
// 처음부터 재생한다. 재생 중이면 다시 시작한다.
inline constexpr Guid SoundGraphEditorPlayCommand{SoundGraphEditorCommandDomain, 1};
inline constexpr Guid SoundGraphEditorStopCommand{SoundGraphEditorCommandDomain, 2};
// 재생 중이면 멈추고 아니면 재생한다(기본 Space).
inline constexpr Guid SoundGraphEditorTogglePlaybackCommand{SoundGraphEditorCommandDomain, 3};
// 출력 노드를 보기 가운데에 두고 고른다. 없으면 원점이다.
inline constexpr Guid SoundGraphEditorHomeCommand{SoundGraphEditorCommandDomain, 4};
inline constexpr Guid SoundGraphEditorCurveWiresCommand{SoundGraphEditorCommandDomain, 5};
inline constexpr Guid SoundGraphEditorLineWiresCommand{SoundGraphEditorCommandDomain, 6};
// Patch 노드의 핀을 부르는 Patch에 맞춘다.
inline constexpr Guid SoundGraphEditorRefreshPatchNodesCommand{SoundGraphEditorCommandDomain, 7};
// 재생하는 동안 연결선에 소리와 값을 보일지 켜고 끈다. 편집기 사용자 설정이라 열린 창 모두에
// 닿는다.
inline constexpr Guid SoundGraphEditorAnimateWiresCommand{SoundGraphEditorCommandDomain, 8};
// Analyzers 탭에 분석기를 보일지 켜고 끈다. 사용자 설정이라 열린 창 모두에 닿는다. Patch 창의 명령
// 목록에는 없다.
inline constexpr Guid SoundGraphEditorShowMeterCommand{SoundGraphEditorCommandDomain, 9};
inline constexpr Guid SoundGraphEditorShowOscilloscopeCommand{SoundGraphEditorCommandDomain, 10};
inline constexpr Guid SoundGraphEditorShowSpectrumCommand{SoundGraphEditorCommandDomain, 11};
inline constexpr Guid SoundGraphEditorShowLoudnessCommand{SoundGraphEditorCommandDomain, 12};
inline constexpr Guid SoundGraphEditorShowVectorscopeCommand{SoundGraphEditorCommandDomain, 13};
inline constexpr Guid SoundGraphEditorShowSpectrogramCommand{SoundGraphEditorCommandDomain, 14};

inline constexpr StringView SoundGraphEditorToolBarName = "AssetEditor.SoundGraphEditor.ToolBar";
inline constexpr StringView SoundGraphPatchEditorToolBarName =
    "AssetEditor.SoundGraphPatchEditor.ToolBar";
// 툴바 묶음이다. Playback은 SoundGraph 툴바에만 있다.
inline constexpr StringView SoundGraphEditorPlaybackSection = "Playback";
inline constexpr StringView SoundGraphEditorToolsSection = "SoundGraphTools";
inline constexpr StringView SoundGraphEditorGraphSection = "Graph";
// 두 툴바가 나눠 쓰는 연결선 하위 메뉴다.
inline constexpr StringView SoundGraphEditorWiresMenuName =
    "AssetEditor.SoundGraphEditor.ToolBar.Wires";
inline constexpr StringView SoundGraphEditorWireShapeSection = "WireShape";
inline constexpr StringView SoundGraphEditorWireActivitySection = "WireActivity";
// SoundGraph 툴바의 분석기 묶음과 하위 메뉴다.
inline constexpr StringView SoundGraphEditorAnalyzersSection = "Analyzers";
inline constexpr StringView SoundGraphEditorAnalyzersMenuName =
    "AssetEditor.SoundGraphEditor.ToolBar.Analyzers";

} // namespace rocks::editor
