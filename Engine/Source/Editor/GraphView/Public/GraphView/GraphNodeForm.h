#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드를 보이는 꼴이다(Docs/Design/NodeGraph 11.4.23절 GD-V167).
enum class GraphNodeForm : uint8 {
    // 제목과 핀의 줄이 있는 보통 상자다.
    Box,
    // 핀의 줄이 없고 테두리에서 끌어 잇는 노드다. 출력 핀 하나와 입력 핀 하나 이하인 종류에 쓴다.
    Border,
    // 두 노드를 잇는 화살표 위의 작은 노드다. 자리를 두 끝에서 계산한다. 입력 핀 하나와 출력 핀
    // 하나인 종류에 쓴다.
    Link
};

} // namespace rocks::editor
