#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlParameterUnit.h"

#include <Core/Move.h>
#include <ToolElements/Charts/ChartTicks.h>

namespace rocks::editor {

ControlUnit ControlUnitOf(audio::ControlParameterKind kind) noexcept {
    switch (kind) {
    case audio::ControlParameterKind::Frequency:
    case audio::ControlParameterKind::FilterFrequency:
    case audio::ControlParameterKind::LowPass:
    case audio::ControlParameterKind::HighPass:
        return ControlUnit::Hertz;
    case audio::ControlParameterKind::Volume:
        return ControlUnit::Decibels;
    case audio::ControlParameterKind::Linear:
    case audio::ControlParameterKind::Scaled:
    case audio::ControlParameterKind::Bipolar:
    case audio::ControlParameterKind::Additive:
        break;
    }

    return ControlUnit::None;
}

StringView ControlUnitSymbol(ControlUnit unit) noexcept {
    switch (unit) {
    case ControlUnit::Hertz:
        return "Hz";
    case ControlUnit::Decibels:
        return "dB";
    case ControlUnit::None:
        break;
    }

    return {};
}

Result<void> AppendControlValue(const audio::ControlParameterValues* parameter, double normalized,
                                String& out) noexcept {
    if (parameter == nullptr) {
        return ui::FormatChartValue(normalized, 0, false, out);
    }

    const float value = audio::ControlNormalizedToUnit(*parameter, static_cast<float>(normalized));
    auto added = ui::FormatChartValue(value, 0, false, out);
    const StringView symbol = ControlUnitSymbol(ControlUnitOf(parameter->kind));
    if (added && !symbol.IsEmpty()) {
        added = out.TryAppend(" ");
        if (added) {
            added = out.TryAppend(symbol);
        }
    }

    if (added) {
        added = out.TryAppend(" (");
    }

    if (added) {
        added = ui::FormatChartValue(normalized, 0, false, out);
    }

    return added ? out.TryAppend(")") : Move(added);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
