#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class GraphCanvas;
class GraphNavigator;

// 창에서 지금 쓰는 캔버스가 적힌 자리다(Docs/Design/NodeGraph 11.4.23절 GD-V177). GraphTabs가 활성
// 탭이 바뀔 때 고쳐 쓰고, 창의 명령과 Members와 Messages가 쓸 때마다 읽는다. 명령 목록은 창보다
// 오래 살 수 있어 이 자리를 함께 쥔다.
//
// 사용 예(명령):
//   [active]() noexcept {
//       if (const SharedPtr<GraphCanvas> canvas = LockOpenGraphCanvas(active->canvas)) { ... }
//   }
//
// UI 스레드 전용이다.
struct GraphActiveCanvas {
    WeakPtr<GraphCanvas> canvas;
    // canvas의 이동이다. GraphTabs가 사라지면 null이다.
    GraphNavigator* navigator = nullptr;
};

} // namespace rocks::editor
