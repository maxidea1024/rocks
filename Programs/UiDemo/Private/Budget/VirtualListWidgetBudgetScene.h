#pragma once

#include "VirtualListBudgetScene.h"
#include "WidgetBudgetScene.h"

namespace rocks::ui::budget {

// VirtualList 장면의 Widget 판이다(Docs/Design/UiToolkit 51.10절 UG6c 5항). 경우(보기 종류 × item
// 수)와 판정은 Element 판과 같다. 보기는 ListViewWidget·모두 펼친 TreeViewWidget·잰 높이
// ListViewWidget(rowHeightMode Measured)이고, 같은 BudgetRowSource를 SetSource로 받는다. 스크롤은
// Widget의 SetScrollOffset이고, 횟수는 Widget이 만든 ListView의 Stats로 센다.
class VirtualListWidgetBudgetScene final : public WidgetBudgetScene {
public:
    ~VirtualListWidgetBudgetScene() noexcept override;

    uint32 CaseCount() const noexcept override;
    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    ListView* CountedView() const noexcept override;
    uint32 ComparisonGroup() const noexcept override;

private:
    // 지금 경우의 목록 Widget(경우마다 새로 만든다 — 앞 것은 놓아 거두어진다)과 그 보기다.
    RootRef<Widget> list_;
    ListView* view_ = nullptr;
};

} // namespace rocks::ui::budget
