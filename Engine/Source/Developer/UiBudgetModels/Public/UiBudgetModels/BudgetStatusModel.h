#pragma once

#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::ui::budget {

// EditorWidget 예산 장면의 상태 막대 글이다(Docs/Design/UiToolkit 51.10절 UG6c 2항). 상태 글
// Widget이 message에 결합한다. 쓰는 규칙은 BudgetCellModel과 같다.
//
// 사용 예:
//   status->SetMessage(Text::FromValue("Frame 12"));
ROCKS_CLASS()
class ROCKS_UIBUDGETMODELS_API BudgetStatusModel final : public Object {
    ROCKS_GENERATED_BODY()
public:
    Result<void> SetMessage(const Text& message) noexcept;
    const Text& Message() const noexcept;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "message", Notify) Text message_;
};

} // namespace rocks::ui::budget
