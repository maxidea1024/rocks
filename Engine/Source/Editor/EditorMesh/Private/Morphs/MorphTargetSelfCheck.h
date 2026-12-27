#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class MeshMorphTools;
class TransactionHistory;
struct PanelSelfCheckContext;

// CheckMorphTargets의 재료다. 참조는 호출 동안 산다.
struct MorphTargetSelfCheckArgs {
    ui::DockManager& docks;
    MeshMorphTools& tools;
    TransactionHistory& history;
    EditorPackageSet& packages;
    ObjectHandle mesh{};
};

// Morph Target Previewer 탭의 셸 self-test다(Docs/Design/MeshEditor 17.10절): 버려도 되는
// 프로젝트의 스킨 메시에 morph 이름 둘을 더하고, 하나만 있는 화면의 메시를 흉내 내어, 가중치를 쓴
// 행과 꺼진 행을 캡처한다. 메시와 앞의 탭은 되돌린다. 실패는 항목마다 Error 로그와 거짓이다.
// context가 프레임·캡처 함수를 주지 않으면 아무것도 하지 않고 참이다.
bool CheckMorphTargets(const MorphTargetSelfCheckArgs& args,
                       const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
