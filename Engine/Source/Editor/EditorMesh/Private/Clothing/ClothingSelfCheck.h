#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class ClothingTab;
class TransactionHistory;
struct PanelSelfCheckContext;

// CheckClothingTab의 재료다. 참조는 호출 동안 산다.
struct ClothingSelfCheckArgs {
    ui::DockManager& docks;
    ClothingTab& tab;
    TransactionHistory& history;
    EditorPackageSet& packages;
    ObjectHandle mesh{};
};

// Clothing 탭의 셸 self-test다(Docs/Design/MeshEditor 12.7절): 버려도 되는 프로젝트의 스킨 메시에
// 천 둘을 만들고, 탭을 열고, 편집 명령으로 마스크를 더해 화면이 따라오는지 보고, 천을 고르기 앞뒤와
// 칠하기를 켠 화면(14.6절)을 캡처한 뒤 탭을 닫는다. 메시는 고친 채로 남는다. 실패는 항목마다 Error
// 로그와 거짓이다. context의 drawFrames가 비었으면 거짓이다.
bool CheckClothingTab(const ClothingSelfCheckArgs& args,
                      const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
