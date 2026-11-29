#pragma once

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Numeric/NumericUnitConversion.h>
#include <UiFramework/Numeric/NumericUnitFormat.h>

// 숫자 Widget(SpinBox·NumericEntryBox·VectorInputBox)의 단위 속성(기호 글자)을 Element 단위
// 설정으로 바꾼다(Docs/Design/UiToolkit 24.8절). 빈 글자는 단위 없음이다.
namespace rocks::ui {

inline constexpr LogCategory LogWidgetNumericUnits{"UiWidget.NumericUnits"};

// 기호 글자가 비었거나 아는 단위인지다.
inline bool IsWidgetUnitSymbol(StringView symbol) noexcept {
    return symbol.IsEmpty() || static_cast<bool>(NumericUnitFromString(symbol));
}

// setter 검사: 두 기호가 비었거나 아는 단위이고, 표시 단위가 있으면 저장 단위와 호환된다
// ("cm"·"kg"은 거부 — 24.8절).
inline bool AreWidgetUnitsValid(StringView unit, StringView display) noexcept {
    if (!IsWidgetUnitSymbol(unit) || !IsWidgetUnitSymbol(display)) {
        return false;
    }

    if (display.IsEmpty()) {
        return true;
    }

    const NumericUnit underlying =
        unit.IsEmpty() ? NumericUnit::Unspecified : NumericUnitFromString(unit).Value();
    return IsNumericDisplayUnitCompatible(
        {.underlying = underlying, .display = NumericUnitFromString(display).Value()});
}

// 단위 속성을 Element 설정으로 바꾼다. 모르는 기호는 경고 로그를 남기고 단위 없이 둔다(직렬화된
// 에셋이 setter를 거치지 않을 수 있다 — 조용히 넘기지 않는다).
inline NumericUnitOptions ResolveWidgetUnits(StringView unit, StringView display,
                                             bool bestFit) noexcept {
    NumericUnitOptions options{.bestFit = bestFit};
    if (!unit.IsEmpty()) {
        if (const Optional<NumericUnit> found = NumericUnitFromString(unit)) {
            options.underlying = found.Value();
        } else {
            Log::Warning(LogWidgetNumericUnits, "Unknown numeric unit '{Unit}'; showing no unit",
                         unit);
        }
    }

    if (!display.IsEmpty()) {
        if (const Optional<NumericUnit> found = NumericUnitFromString(display)) {
            options.display = found.Value();
            if (!IsNumericDisplayUnitCompatible(options)) {
                Log::Warning(LogWidgetNumericUnits,
                             "Display unit '{Display}' is not compatible with unit '{Unit}'; using "
                             "the underlying unit",
                             display, unit);
                options.display = {};
            }
        } else {
            Log::Warning(LogWidgetNumericUnits,
                         "Unknown display unit '{Unit}'; using the underlying unit", display);
        }
    }

    return options;
}

} // namespace rocks::ui
