#pragma once

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <GraphView/GraphViewTransform.h>

namespace rocks::editor {

// 캔버스가 보이는 그래프를 바꾼 까닭이다.
enum class GraphSwitchCause : uint8 {
    // 누가 그래프를 열었다(SetGraph, ShowNodes — 찾기 결과와 진단에서 간 것도 든다).
    Opened,
    // 보던 그래프가 문서에서 사라져 남은 그래프로 돌아갔다.
    Removed,
    // 모델을 바꿨다(SetModel). 앞의 그래프는 다른 문서의 것이다.
    ModelChanged
};

// 캔버스가 보이는 그래프를 바꾼 일 하나다(Docs/Design/NodeGraph 11.4.20절 GD-V155,
// GraphCanvas::SetOnGraphSwitched).
struct GraphSwitch {
    // 떠난 그래프다. 없었거나 모델을 바꿨으면 0이다.
    Guid from{};
    // 떠날 때의 보기다. 아직 맞추지 않았거나 사라진 그래프면 비었다.
    Optional<GraphViewTransform> fromView{};
    // 지금 그래프다. 보일 그래프가 없으면 0이다.
    Guid to{};
    GraphSwitchCause cause = GraphSwitchCause::Opened;
};

// 그래프 사이를 옮기는 키와 단추의 뜻이다(11.4.20절 GD-V157, GraphCanvas::SetOnNavigate).
enum class GraphNavigation : uint8 {
    Back,
    Forward,
    Parent,
    Child
};

} // namespace rocks::editor
