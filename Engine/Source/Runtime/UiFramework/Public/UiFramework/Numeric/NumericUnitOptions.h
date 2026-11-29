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
};

} // namespace rocks::ui
