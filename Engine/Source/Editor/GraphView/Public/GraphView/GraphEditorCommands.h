#pragma once

#include <Core/Result.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <UiFramework/Application/Commands.h>

// 그래프 편집기 명령 정의다(Docs/Design/NodeGraph 11.4.8절 GD-V71): GraphView 모듈이 셸에 올리는
// Strata.GraphEditor 셋의 명령·문구·기본 단축키를 한 곳에서 정한다. 셸 없이 캔버스를 쓰는 곳(시험
// 대역)도 같은 정의를 쓴다.
//
// 사용 예:
//   ui::CommandSet set(allocator);
//   if (auto defined = DefineGraphEditorCommands(set); !defined) { return defined; }
//   (void)set.SetParent(generic);
namespace rocks::editor {

// set에 그래프 편집기 명령을 범주 "Graph Editor"로 더한다: Delete and Reconnect(Shift+Delete, 보조
// Shift+BackSpace — UE DeleteAndReconnectNodes), Align 6종·Straighten Connection(s)·Distribute 2종·
// Stack 2종·Select Downstream/Upstream Nodes·Auto Arrange(11.4.9절 GD-V81). 명령마다 id로 찾아 없는
// 것만 더한다(다시 시작한 모듈 — 여러 번 불러도 같다). 부모·등록은 호출자가 한다.
//
// 오류: 할당 실패·셋 거부(같은 단축키가 이미 셋에 있음)는 셋 Add의 오류다. 정의는 set에 산다.
ROCKS_GRAPHVIEW_API Result<void> DefineGraphEditorCommands(ui::CommandSet& set) noexcept;

} // namespace rocks::editor
