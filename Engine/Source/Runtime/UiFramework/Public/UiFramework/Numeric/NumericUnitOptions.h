#pragma once

#include <Core/Optional.h>
#include <UiFramework/Numeric/NumericUnit.h>

namespace rocks::ui {

// 칸의 단위다(Docs/Design/UiToolkit 24.4절 — UE TNumericUnitTypeInterface).
struct NumericUnitOptions {
    // 값이 저장된 단위다. Unspecified면 단위 없이 24.2절 그대로다.
    NumericUnit underlying = NumericUnit::Unspecified;
    // 고정 표시 단위다(UE FixedDisplayUnits). 저장 단위와 호환되어야 한다 — 숫자 입력의 SetUnits는
    // 호환되지 않으면 InvalidArgument다(UE는 조용히 무시한다).
    Optional<NumericUnit> display{};
    // 고정 표시 단위가 없을 때 크기에 맞는 단위로 표시한다(UE QuantizeUnitsToBestFit).
    bool bestFit = false;
    // 저장 단위 기호를 숨긴다(Docs/Design/UiToolkit 24.4절 — UE에 없는 보강, UE는 표시를 끄면
    // 단위 입력도 받지 않는다). 글자로는 저장 단위 값만 쓰고, 글자에서는 저장 단위를 기본으로 단위
    // 수식을 받는다(cm 칸에 "1m" → 100). 저장 단위가 있어야 하고 display·bestFit과 함께 쓰지 않는다
    // — 어기면 숫자 입력의 SetUnits가 InvalidArgument다.
    //
    // 사용 예:
    //   (void)spin.SetUnits({.underlying = NumericUnit::Centimeters, .hideUnits = true});
    bool hideUnits = false;
};

} // namespace rocks::ui
