#include <UiBudgetModels/BudgetCellModel.generated.h>
#include <UiBudgetModels/BudgetModelTypes.h>
#include <UiBudgetModels/BudgetStatusModel.generated.h>
#include <UiBudgetModels/UiBudgetModels.module.generated.h>

#include <Core/Move.h>

namespace rocks::ui::budget {

Result<void> RegisterBudgetModelTypes(ModuleRegistration& registration) noexcept {
    return generated::UiBudgetModels::RegisterModuleTypes(registration);
}

Result<void> BudgetCellModel::SetTitle(const Text& title) noexcept {
    title_ = title.Clone();
    return NotifyChanged<&BudgetCellModel::title_>();
}

Result<void> BudgetCellModel::SetValue(const Text& value) noexcept {
    value_ = value.Clone();
    return NotifyChanged<&BudgetCellModel::value_>();
}

Result<void> BudgetCellModel::SetProgress(float progress) noexcept {
    auto changed = SetAndNotify<&BudgetCellModel::progress_>(progress);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

const Text& BudgetCellModel::Title() const noexcept {
    return title_;
}

const Text& BudgetCellModel::Value() const noexcept {
    return value_;
}

float BudgetCellModel::Progress() const noexcept {
    return progress_;
}

Result<void> BudgetStatusModel::SetMessage(const Text& message) noexcept {
    message_ = message.Clone();
    return NotifyChanged<&BudgetStatusModel::message_>();
}

const Text& BudgetStatusModel::Message() const noexcept {
    return message_;
}

} // namespace rocks::ui::budget
