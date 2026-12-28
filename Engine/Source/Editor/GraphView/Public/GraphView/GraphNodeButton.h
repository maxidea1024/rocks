#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드에 붙은 작은 단추다. 화살표 둘은 노드의 일부를 펼치고 접는다. 접힘은 노드 배치(NodeLayout)에
// 저장한다.
enum class GraphNodeButton : uint8 {
    // 고급 핀 묶음의 화살표다(본문 맨 아래 줄 — Docs/Design/NodeGraph 11.4.11절 ME0c).
    AdvancedPins,
    // 도메인 본문의 화살표다(제목 오른쪽 — 11.4.17절 GD-V142).
    Body,
    // 편집기의 미리보기로 이 노드를 보는 눈이다(본문 화살표 왼쪽 — 11.4.17절 GD-V144). 배치도
    // 문서도 바꾸지 않는다.
    Preview,
    // 편집기가 두는 단추다(GraphNodeControls — 11.4.18절). 입력 핀 아래, 출력 핀 아래, 제목
    // 오른쪽이다.
    AddInput,
    AddOutput,
    Menu
};

inline constexpr usize GraphNodeButtonCount = 6;

} // namespace rocks::editor
