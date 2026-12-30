#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 호스트가 거르고 처리하는 노드 메뉴다(GraphCanvas::OpenNodeTypeMenu). 노드를 만들면서 값도 정하는
// 때처럼 캔버스의 기본 만들기로 모자랄 때 쓴다. 두 delegate는 UI 스레드에서 불린다.
struct GraphNodeTypeMenu {
    // 보일 노드 종류다(거짓이면 뺀다). 메뉴를 여는 동안 문서를 읽는 중에 불리므로 문서를 고치지
    // 않는다.
    Delegate<bool(Name)> accepts{};
    // 고른 종류와 메뉴를 연 그래프와 그래프 점이다. 메뉴를 닫은 뒤 불린다. 문서를 고쳐도 된다.
    Delegate<void(Name, Guid, Vec2)> chosen{};
};

} // namespace rocks::editor
