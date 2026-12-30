#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 고급 핀 화살표 줄 단추 상태다(Docs/Design/NodeGraph 11.4.11절 ME0c — UE SCheckBox 단추
// Graph.Node.AdvancedView). 캔버스가 hover·누름으로 정하고 노드 Element가 바탕을 그린다.
enum class GraphAdvancedArrowState : uint8 {
    // 바탕 없음이다.
    Normal,
    // 포인터가 줄 위에 있다(advancedArrowHoverColor).
    Hovered,
    // 줄을 누른 채 포인터가 줄 위에 있다(advancedArrowPressedColor).
    Pressed
};

} // namespace rocks::editor
