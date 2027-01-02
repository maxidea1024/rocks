#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

// 그래프 편집기 명령 셋이다(Docs/Design/NodeGraph 11.4.8절 GD-V71 — UE FGraphEditorCommands, 문맥
// "GraphEditor"). GraphView 모듈이 시작할 때 셸 명령 등록부에 올리고(부모는 Strata.Generic),
// 그래프 캔버스를 쓰는 패널은 FindSet으로 찾아 GraphCanvas::SetCommands에 준다.
//
// 사용 예:
//   const ui::CommandSet* generic = commands.FindSet(GenericCommandSetName);
//   const ui::CommandSet* graph = commands.FindSet(GraphEditorCommandSetName);
//   (void)canvas.SetCommands(generic, graph, &commands.Bindings());
namespace rocks::editor {

inline constexpr StringView GraphEditorCommandSetName = "Strata.GraphEditor";

// 명령 id 영역이다("STRAGRED" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 GraphEditorCommandDomain = 0x5354524147524544ull;

// 선택 노드를 지우고 그 노드를 지나던 연결을 다시 잇는다(UE DeleteAndReconnectNodes —
// Shift+Delete·Shift+BackSpace, GD-V75).
inline constexpr Guid GraphDeleteAndReconnectCommand{GraphEditorCommandDomain, 1};

// 노드 정렬이다(UE AlignNodesTop…AlignNodesRight — Shift+W·Shift+Alt+W·Shift+S·Shift+A·
// Shift+Alt+S·Shift+D, 11.4.9절 GD-V81).
inline constexpr Guid GraphAlignTopCommand{GraphEditorCommandDomain, 2};
inline constexpr Guid GraphAlignMiddleCommand{GraphEditorCommandDomain, 3};
inline constexpr Guid GraphAlignBottomCommand{GraphEditorCommandDomain, 4};
inline constexpr Guid GraphAlignLeftCommand{GraphEditorCommandDomain, 5};
inline constexpr Guid GraphAlignCenterCommand{GraphEditorCommandDomain, 6};
inline constexpr Guid GraphAlignRightCommand{GraphEditorCommandDomain, 7};
// 연결 곧게 펴기다(UE StraightenConnections — Q).
inline constexpr Guid GraphStraightenCommand{GraphEditorCommandDomain, 8};
// 분배·쌓기다(UE DistributeNodes*·StackNodes* — 단축키 없음).
inline constexpr Guid GraphDistributeHorizontallyCommand{GraphEditorCommandDomain, 9};
inline constexpr Guid GraphDistributeVerticallyCommand{GraphEditorCommandDomain, 10};
inline constexpr Guid GraphStackHorizontallyCommand{GraphEditorCommandDomain, 11};
inline constexpr Guid GraphStackVerticallyCommand{GraphEditorCommandDomain, 12};
// 상하류 선택이다(UE FMaterialEditorCommands SelectDownstreamNodes·SelectUpstreamNodes — 공용 셋).
inline constexpr Guid GraphSelectDownstreamCommand{GraphEditorCommandDomain, 13};
inline constexpr Guid GraphSelectUpstreamCommand{GraphEditorCommandDomain, 14};
// 자동 배치다(UE에 없음 — Shift+Q).
inline constexpr Guid GraphAutoArrangeCommand{GraphEditorCommandDomain, 15};
// 주석 상자를 만든다(UE CreateComment — C, 11.4.12절 GD-V92).
inline constexpr Guid GraphCreateCommentCommand{GraphEditorCommandDomain, 16};
// 주인 노드가 있는 그래프로 간다(UE NavigateToParent — Page Up, 11.4.20절 GD-V157). 고른 것이 없을
// 때의 Backspace도 같지만 Delete의 보조 키와 겹쳐 캔버스가 직접 받는다.
inline constexpr Guid GraphGoToParentCommand{GraphEditorCommandDomain, 17};
// 하위 그래프 목록을 연다(UE NavigateToChild — Page Down).
inline constexpr Guid GraphGoToChildCommand{GraphEditorCommandDomain, 18};
// 고른 노드와 주석을 접은 그래프 하나로 옮기고, 고른 접힌 노드를 편다(UE CollapseNodes, ExpandNodes
// — 단축키 없음, 11.4.27절).
inline constexpr Guid GraphCollapseNodesCommand{GraphEditorCommandDomain, 19};
inline constexpr Guid GraphExpandNodesCommand{GraphEditorCommandDomain, 20};

// 보기 북마크다(UE QuickJump·SetQuickJump·ClearQuickJump·ClearAllQuickJumps, 11.4.14절 GD-V120).
// 번호는 0부터 GraphQuickJumpCount 앞까지다.
//
// 사용 예(3번 자리로 가는 메뉴 항목):
//   (void)menu.AddCommand(GraphQuickJumpCommand(3));
inline constexpr uint32 GraphQuickJumpCount = 10;

// number번 자리로 간다(Shift+숫자).
constexpr Guid GraphQuickJumpCommand(uint32 number) noexcept {
    return Guid{GraphEditorCommandDomain, 100 + number};
}

// 지금 보기를 number번에 적는다(Ctrl+숫자).
constexpr Guid GraphSetQuickJumpCommand(uint32 number) noexcept {
    return Guid{GraphEditorCommandDomain, 110 + number};
}

// number번을 지운다.
constexpr Guid GraphClearQuickJumpCommand(uint32 number) noexcept {
    return Guid{GraphEditorCommandDomain, 120 + number};
}

inline constexpr Guid GraphClearAllQuickJumpsCommand{GraphEditorCommandDomain, 130};

} // namespace rocks::editor
