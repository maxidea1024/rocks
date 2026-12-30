#pragma once

#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::ui::budget {

// GameWidget 예산 장면의 칸 하나가 보이는 값이다(Docs/Design/UiToolkit 51.10절 UG6c 2항 — UE MVVM
// ViewModel). 칸 Widget은 이 객체의 Notify 필드에 결합하고, 장면은 setter만 부른다.
//
// 사용 예(소유 스레드의 ObjectAccessScope 안):
//   model->SetValue(Text::FromValue("12"));   // 결합된 값 글이 바로 바뀐다
//   model->SetProgress(0.5f);
//
// setter의 오류는 통지 오류다(값은 이미 바뀌었다). 등록되지 않은(Registry 밖) 객체는 통지 없이
// 값만 바꾼다.
ROCKS_CLASS()
class ROCKS_UIBUDGETMODELS_API BudgetCellModel final : public Object {
    ROCKS_GENERATED_BODY()
public:
    Result<void> SetTitle(const Text& title) noexcept;
    Result<void> SetValue(const Text& value) noexcept;
    // 같은 값이면 통지하지 않는다(UE UE_MVVM_SET_PROPERTY_VALUE).
    Result<void> SetProgress(float progress) noexcept;
    const Text& Title() const noexcept;
    const Text& Value() const noexcept;
    float Progress() const noexcept;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "title", Notify) Text title_;
    ROCKS_PROPERTY(ReadOnly, Name = "value", Notify) Text value_;
    ROCKS_PROPERTY(ReadOnly, Name = "progress", Notify) float progress_ = 0;
};

} // namespace rocks::ui::budget
