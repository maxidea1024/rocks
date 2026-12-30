#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 그래프 화면의 핀 표시 방식이다(Docs/Design/NodeGraph 11.4절 NG5b — UE SGraphEditor::
// EPinVisibility). 흐름 핀은 어느 방식에서도 숨기지 않는다(UE exec 핀).
enum class GraphPinVisibility : uint8 {
    // 모든 핀을 보인다(고급 핀 규칙은 따로 — 고급 화살표 줄은 이 방식에서만 둔다).
    All,
    // 연결 없는 핀을 숨긴다.
    HideNoConnection,
    // 연결도 기본값도 없는 핀을 숨긴다. 기본값이 있는 핀은 입력 Data 핀이고 valuePolicy가 Hidden이
    // 아닌 것이다(연결 없는 출력 핀은 숨는다).
    HideNoConnectionNoDefault
};

} // namespace rocks::editor
