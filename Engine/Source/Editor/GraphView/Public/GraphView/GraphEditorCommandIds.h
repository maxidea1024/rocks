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

} // namespace rocks::editor
