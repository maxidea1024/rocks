#pragma once

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class MeshCurveTools;
class SkeletonDetailsTab;
class TransactionHistory;
struct PanelSelfCheckContext;

// CheckCurveInfos의 재료다. 참조는 호출 동안 산다.
struct CurveInfoSelfCheckArgs {
    ui::DockManager& docks;
    MeshCurveTools& tools;
    SkeletonDetailsTab& details;
    TransactionHistory& history;
};

// Anim Curves 탭의 셸 self-test다(Docs/Design/MeshEditor 17.11절 MX9g2): 버려도 되는 프로젝트의
// 스킨 메시에 커브 셋을 더하고, 표시와 연결 본을 넣은 커브 하나를 골라 목록과 Details를 캡처한다.
// 메시와 앞의 탭은 되돌린다. 실패는 항목마다 Error 로그와 거짓이다. context가 프레임·캡처 함수를
// 주지 않으면 아무것도 하지 않고 참이다.
bool CheckCurveInfos(const CurveInfoSelfCheckArgs& args,
                     const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
