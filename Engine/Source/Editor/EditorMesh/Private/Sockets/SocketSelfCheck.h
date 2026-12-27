#pragma once

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class MeshSocketTools;
struct PanelSelfCheckContext;

// 셸 self-test의 Socket Manager 검사다(Docs/Design/MeshEditor 16.5절): 버려도 되는 메시에 소켓 둘을
// 만들고, 하나를 고른 탭과 둘을 고른 탭을 캡처한 뒤 Details 탭으로 돌아온다. context가 프레임·캡처
// 함수를 주지 않으면 아무것도 하지 않고 참이다. 실패는 항목마다 Error 로그와 거짓이다.
bool CheckMeshSockets(ui::DockManager& docks, MeshSocketTools& tools,
                      const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
