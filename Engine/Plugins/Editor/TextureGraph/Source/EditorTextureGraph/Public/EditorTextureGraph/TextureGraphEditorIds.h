#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 텍스처 그래프 편집기의 셸 등록 이름과 탭·명령 id다(Docs/Design/TextureGraph.ko.md 7장). 사용자
// 배치 파일과 단축키 파일이 가리키므로 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바에 항목을 더할 때
// 쓴다.
inline constexpr StringView TextureGraphEditorName = "TextureGraphEditor";
inline constexpr StringView TextureGraphEditorPreviewTab = "TextureGraphEditor.Preview";
inline constexpr StringView TextureGraphEditorSurfaceTab = "TextureGraphEditor.Surface";
inline constexpr StringView TextureGraphEditorHistogramTab = "TextureGraphEditor.Histogram";
inline constexpr StringView TextureGraphEditorPaletteTab = "TextureGraphEditor.Palette";
inline constexpr StringView TextureGraphEditorGraphTab = "TextureGraphEditor.Graph";

// 명령 셋이다(부모는 GraphEditor 셋).
inline constexpr StringView TextureGraphEditorCommandSetName = "Strata.TextureGraphEditor";
// 명령 id 영역이다("TEXGRAPH").
inline constexpr uint64 TextureGraphEditorCommandDomain = 0x5445584752415048ull;
// 내보낼 출력을 고르는 창을 연다.
inline constexpr Guid TextureGraphEditorExportCommand{TextureGraphEditorCommandDomain, 1};
// 출력 노드를 보기 가운데에 두고 고른다. 없으면 원점이다.
inline constexpr Guid TextureGraphEditorHomeCommand{TextureGraphEditorCommandDomain, 2};
inline constexpr Guid TextureGraphEditorCurveWiresCommand{TextureGraphEditorCommandDomain, 3};
inline constexpr Guid TextureGraphEditorLineWiresCommand{TextureGraphEditorCommandDomain, 4};
// 미리보기를 두 번씩 이어 붙여 보일지 켜고 끈다(이음매 확인).
inline constexpr Guid TextureGraphEditorTilePreviewCommand{TextureGraphEditorCommandDomain, 5};
// 미리보기가 보이는 채널이다.
inline constexpr Guid TextureGraphEditorColorChannelCommand{TextureGraphEditorCommandDomain, 6};
inline constexpr Guid TextureGraphEditorRedChannelCommand{TextureGraphEditorCommandDomain, 7};
inline constexpr Guid TextureGraphEditorGreenChannelCommand{TextureGraphEditorCommandDomain, 8};
inline constexpr Guid TextureGraphEditorBlueChannelCommand{TextureGraphEditorCommandDomain, 9};
inline constexpr Guid TextureGraphEditorAlphaChannelCommand{TextureGraphEditorCommandDomain, 10};
// 그래프를 고칠 때마다 미리보기를 다시 계산할지 켜고 끈다.
inline constexpr Guid TextureGraphEditorAutoUpdateCommand{TextureGraphEditorCommandDomain, 11};
// 미리보기를 지금 다시 계산한다.
inline constexpr Guid TextureGraphEditorUpdateCommand{TextureGraphEditorCommandDomain, 12};

inline constexpr StringView TextureGraphEditorToolBarName =
    "AssetEditor.TextureGraphEditor.ToolBar";
inline constexpr StringView TextureGraphEditorExportSection = "Export";
inline constexpr StringView TextureGraphEditorPreviewSection = "Preview";
inline constexpr StringView TextureGraphEditorGraphSection = "Graph";
inline constexpr StringView TextureGraphEditorWiresMenuName =
    "AssetEditor.TextureGraphEditor.ToolBar.Wires";
inline constexpr StringView TextureGraphEditorWireShapeSection = "WireShape";
inline constexpr StringView TextureGraphEditorChannelsMenuName =
    "AssetEditor.TextureGraphEditor.ToolBar.Channels";
inline constexpr StringView TextureGraphEditorChannelSection = "Channel";

} // namespace rocks::editor
