#pragma once

#include <UiFramework/Numeric/NumericUnit.h>

namespace rocks::ui {

// 단위가 붙은 값이다.
struct NumericUnitValue {
    double value = 0;
    NumericUnit unit = NumericUnit::Unspecified;
};

} // namespace rocks::ui
