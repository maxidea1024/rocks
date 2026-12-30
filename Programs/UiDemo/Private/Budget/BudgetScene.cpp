#include "BudgetScene.h"

namespace rocks::ui::budget {

uint32 BudgetScene::CaseCount() const noexcept {
    return 1;
}

usize BudgetScene::ExpectedPaintingElements() const noexcept {
    return 0;
}

ListView* BudgetScene::CountedView() const noexcept {
    return nullptr;
}

BudgetTargets BudgetScene::Targets() const noexcept {
    return {};
}

uint32 BudgetScene::ComparisonGroup() const noexcept {
    return 0;
}

} // namespace rocks::ui::budget
