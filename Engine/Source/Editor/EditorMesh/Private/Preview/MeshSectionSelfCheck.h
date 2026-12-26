#pragma once

namespace rocks::editor {

class MeshEditorWindow;
struct PanelSelfCheckContext;

// 섹션 고르기의 셸 self-test다(Docs/Design/MeshEditor 13.9절 MX5b): 메시가 보이는 스킨 메시 창에서
// viewport 가운데를 실제로 클릭해 섹션을 강조하고, F로 그 섹션을 맞추고, 격리한 화면과 오른쪽
// 클릭의 섹션 메뉴를 캡처한 뒤 모두 되돌린다. 실패는 항목마다 Error 로그와 거짓이다. context의
// drawFrames나 capture가 비었거나 미리보기 장면이 없으면 아무것도 하지 않고 참이다.
bool CheckSectionPicking(MeshEditorWindow& window, const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
