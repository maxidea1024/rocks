#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드에서 화살표로 펼치고 접는 것이다. 둘 다 노드 배치(NodeLayout)에 저장한다.
enum class GraphNodeFold : uint8 {
    // 고급 핀 묶음이다(본문 맨 아래 화살표 줄 — Docs/Design/NodeGraph 11.4.11절 ME0c).
    AdvancedPins,
    // 도메인 본문이다(제목 오른쪽 화살표 — 11.4.17절 GD-V142).
    Body
};

} // namespace rocks::editor
