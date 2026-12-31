#pragma once

#include <Core/Optional.h>
#include <GraphView/GraphNodeActivityKind.h>

namespace rocks::editor {

// 돌지 않는 노드(GraphNodeActivityKind::Idle)의 투명도다.
inline constexpr float GraphIdleNodeOpacity = 0.5f;

// 노드 하나가 지금 얼마나 도는가다(Docs/Design/NodeGraph 11.4.24절 GD-V178).
struct GraphNodeActivity {
    GraphNodeActivityKind kind = GraphNodeActivityKind::None;
    // 0에서 1까지의 세기다. Running만 쓴다. 넘거나 비유한 값은 자른다.
    float level = 0.0f;
    // 연결 노드의 원 둘레에 보일 비율(0에서 1)이다. 비면 없다. Running만 쓴다.
    Optional<float> progress;
    // 노드 위의 글의 번호다. 0이면 없다. 보이는 글이 달라질 때만 다른 번호를 준다.
    uint32 caption = 0;

    bool operator==(const GraphNodeActivity&) const noexcept = default;
};

} // namespace rocks::editor
