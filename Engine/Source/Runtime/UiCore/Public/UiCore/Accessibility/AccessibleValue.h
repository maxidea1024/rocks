#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <UiCore/Accessibility/AccessibleValueKind.h>

namespace rocks::ui {

// 요소가 내주는 값이다(Element::GetAccessibleValue).
//
// 사용 예:
//   Result<void> Gauge::GetAccessibleValue(AccessibleValue& value) const noexcept {
//       value.SetNumber(value_, 0, 100, 1, true);
//       return Result<void>::Success();
//   }
struct AccessibleValue {
    explicit AccessibleValue(Allocator& allocator) noexcept : text(allocator) {
    }

    // 수 값으로 만든다. 유한하지 않은 값이면 값 없음이 된다.
    void SetNumber(double current, double lowest, double highest, double increment,
                   bool fixed) noexcept {
        if (!math::IsFinite(current) || !math::IsFinite(lowest) || !math::IsFinite(highest) ||
            !math::IsFinite(increment)) {
            return;
        }

        kind = AccessibleValueKind::Number;
        readOnly = fixed;
        number = current;
        minimum = lowest;
        maximum = highest;
        step = increment;
    }

    AccessibleValueKind kind = AccessibleValueKind::None;
    bool readOnly = false;
    // 비밀번호 칸이다. text는 비운다.
    bool password = false;
    String text;
    double number = 0;
    double minimum = 0;
    double maximum = 0;
    // 키를 한 번 눌렀을 때 바뀌는 크기다. 0은 모름이다.
    double step = 0;
};

} // namespace rocks::ui
