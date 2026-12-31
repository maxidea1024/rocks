#pragma once

#include <GraphView/GraphNodeForm.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 양 끝이 반원인 모서리다. 실제로 그릴 때는 높이의 절반으로 줄인다.
inline constexpr float GraphPillCornerRadius = 1.0e6f;
// 테두리 노드의 모서리를 따로 정하지 않았을 때의 반지름이다.
inline constexpr float GraphBorderCornerRadius = 4.0f;

// 노드 종류 하나의 모양이다(GraphVisualRegistry::SetNodeShape). 등록하지 않은 종류는 보통 상자다.
struct GraphNodeShape {
    GraphNodeForm form = GraphNodeForm::Box;
    // 테두리 노드의 모서리다. 높이의 절반을 넘지 않는다. 다른 꼴에는 쓰지 않는다.
    float cornerRadius = GraphBorderCornerRadius;
    // 처음 아이콘이다. 노드마다 다른 것은 GraphPinPresenter::PresentNode가 바꾼다. 비면 없다.
    ui::VectorImageKey icon;
};

} // namespace rocks::editor
