#pragma once

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class MeshCollisionTools;
struct PanelSelfCheckContext;

// 충돌 도구의 셸 self-test다(Docs/Design/MeshEditor 16.4절): 툴바의 Collision 메뉴를 펼친 화면과
// Convex Decomposition 탭을 연 화면을 캡처하고 탭을 닫는다. 메시는 고치지 않는다. 실패는 항목마다
// Error 로그와 거짓이다. context의 drawFrames나 capture가 비었으면 아무것도 하지 않고 참이다.
bool CheckMeshCollision(ui::DockManager& docks, MeshCollisionTools& tools,
                        const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
