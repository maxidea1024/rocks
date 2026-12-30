#pragma once

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class MeshCurveTools;
class NameFindTab;
class TransactionHistory;
struct PanelSelfCheckContext;

// CheckNameFind의 재료다. 참조는 호출 동안 산다.
struct NameFindSelfCheckArgs {
    ui::DockManager& docks;
    NameFindTab& tab;
    MeshCurveTools& curves;
    TransactionHistory& history;
};

// Find/Replace 탭의 셸 self-test다(Docs/Design/MeshEditor 17.12절 MX9h2): 버려도 되는 프로젝트의
// 스킨 메시에 커브 둘을 더하고, 탭을 열어 저장하지 않은 그 이름을 찾은 화면을 캡처한다. 메시와
// 탭은 되돌린다. 실패는 항목마다 Error 로그와 거짓이다. context가 프레임·캡처 함수를 주지 않으면
// 아무것도 하지 않고 참이다.
bool CheckNameFind(const NameFindSelfCheckArgs& args,
                   const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
