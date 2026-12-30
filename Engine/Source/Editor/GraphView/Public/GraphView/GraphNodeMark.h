#pragma once

#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 노드의 왼쪽 위 모서리에 걸친 작은 표시의 모양이다(Docs/Design/NodeGraph 11.4.25절 GD-V184).
// GraphNodeMarkSource가 준다. 아이콘이 비면 표시가 없다.
struct GraphNodeMark {
    ui::VectorImageKey icon;
    // 아이콘을 칠할 색이다.
    ui::ColorRef color;
    // 0에서 1이다.
    float opacity = 1.0f;

    friend bool operator==(const GraphNodeMark&, const GraphNodeMark&) noexcept = default;
};

} // namespace rocks::editor
