#pragma once

#include <Base/Types.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 노드 하나를 보이는 모양 가운데 노드마다 달라지는 것이다(GraphPinPresenter::PresentNode가 고친다 —
// 들어올 때는 종류의 모양인 GraphNodeShape의 값이다).
struct GraphNodePresentation {
    // 연결 노드의 아이콘은 화살표의 방향으로 돌아간다. 오른쪽을 보는 그림이어야 한다.
    ui::VectorImageKey icon;
    // 아이콘의 구석에 겹치는 작은 표시다. 돌아가지 않는다. 비면 없다.
    ui::VectorImageKey badge;
    // 꺼 둔 노드처럼 반쯤 투명하게 보인다.
    bool translucent = false;
    // 같은 두 노드를 잇는 연결 노드를 나란히 놓는 차례다. 작은 것이 출발에 가깝다. 같으면 id
    // 순이다.
    int64 order = 0;
};

} // namespace rocks::editor
