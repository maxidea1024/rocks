#pragma once

#include "GameBudgetScene.h"
#include "WidgetBudgetScene.h"

#include <UiBudgetModels/BudgetCellModel.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui::budget {

// Game 장면의 Widget 판이다(Docs/Design/UiToolkit 51.10절 UG6c 3항). 칸 하나를 코드로 지은
// WidgetAsset(세로 상자에 이름·값 TextLabelWidget, ProgressBarWidget, 왼쪽 정렬 ButtonWidget 안
// ImageWidget)으로 Compile하고, 칸마다 자기 BudgetCellModel로 Instantiate해 UniformGridPanelWidget
// 10 × 10에 둔다. 이름·값·진행률은 ViewModel 결합이고, 갱신은 Element 판과 같은 순서로 모델
// setter만 부른다(통지 → 결합 → Widget setter → 셰이핑이 모델 갱신 시간에 든다).
class GameWidgetBudgetScene : public WidgetBudgetScene {
public:
    explicit GameWidgetBudgetScene(Allocator& allocator) noexcept;
    ~GameWidgetBudgetScene() noexcept override;

    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    usize ExpectedPaintingElements() const noexcept override;
    BudgetTargets Targets() const noexcept override;

protected:
    // 칸 cell(index번째)을 grid에 넣기 전에 감싼다. 돌려준 Widget이 칸 자리에 놓인다. 기본은
    // 그대로다.
    virtual Result<ObjectHandle> WrapCell(ObjectHandle cell, uint32 index,
                                          uint32 caseIndex) noexcept;

private:
    // 칸 WidgetAsset을 짓고 Compile한다(모델 하나가 이미 있어야 필드 ID를 읽는다).
    Result<WidgetTemplate> CompileCell(ObjectRegistry& objects) noexcept;
    // 칸 index를 인스턴스로 만들어 grid에 둔다.
    Result<void> AddCell(const WidgetTemplate& cell, ObjectHandle grid, uint32 index,
                         uint32 caseIndex) noexcept;

    Allocator& allocator_;
    // 칸 순서의 모델이다(Widget 결합의 원천 — 인스턴스의 viewModel도 참조한다).
    Array<RootRef<BudgetCellModel>> models_;
    uint64 updates_ = 0;
};

} // namespace rocks::ui::budget
