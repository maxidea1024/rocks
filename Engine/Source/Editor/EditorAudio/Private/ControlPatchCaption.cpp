#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCaption.h"

#include "ControlParameterUnit.h"
#include "ControlPatchInputState.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral TitleText =
    Loc("ControlPatchEditor.CurveTitle", "{Bus}: {Input} to {Output}");
constexpr TextLiteral ExternalTitleText =
    Loc("ControlPatchEditor.ExternalCurveTitle",
        "{Bus}: {Input} to {Output}, External Curve ''{Curve}''");
constexpr TextLiteral AxisUnitText = Loc("ControlPatchEditor.AxisWithUnit", "{Parameter} ({Unit})");
constexpr TextLiteral NormalizedText = Loc("ControlPatchEditor.Normalized", "Normalized");
constexpr TextLiteral BusUnsetText = Loc("ControlPatchEditor.BusUnset", "Bus (Unset)");
constexpr TextLiteral BusMissingText = Loc("ControlPatchEditor.BusMissing", "Bus (Not Found)");
constexpr TextLiteral ParameterMissingText =
    Loc("ControlPatchEditor.ParameterMissing", "Parameter (Not Found)");

Text AxisText(const ControlPatchAxis& axis) noexcept {
    switch (axis.state) {
    case ControlReferenceState::Unset:
        return Text(NormalizedText);
    case ControlReferenceState::Missing:
        return Text(ParameterMissingText);
    case ControlReferenceState::Set:
        break;
    }

    const StringView unit = ControlUnitSymbol(ControlUnitOf(axis.values.kind));
    Text name = Text::FromValue(axis.name.View());
    return unit.IsEmpty()
               ? Move(name)
               : Text::Format(AxisUnitText, {{"Parameter", name}, {"Unit", Text::FromValue(unit)}});
}

Text BusText(const ControlPatchInputState& state) noexcept {
    switch (state.bus) {
    case ControlReferenceState::Unset:
        return Text(BusUnsetText);
    case ControlReferenceState::Missing:
        return Text(BusMissingText);
    case ControlReferenceState::Set:
        break;
    }

    return Text::FromValue(state.busName.View());
}

Optional<audio::ControlParameterValues> ValuesOf(const ControlPatchAxis& axis) noexcept {
    return axis.state == ControlReferenceState::Set
               ? Optional<audio::ControlParameterValues>(axis.values)
               : Optional<audio::ControlParameterValues>();
}

// 이름에 줄바꿈이 없으므로 줄마다 나누면 다른 이름이 같은 글자가 되지 않는다.
Result<void> AppendKey(String& out, ControlReferenceState state, StringView name) noexcept {
    const char mark[] = {static_cast<char>('0' + static_cast<uint8>(state))};
    auto added = out.TryAppend(StringView(mark, 1));
    if (added) {
        added = out.TryAppend(name);
    }

    return added ? out.TryAppend("\n") : Move(added);
}

} // namespace

Text ControlPatchTitle(const ControlPatchInputState& state) noexcept {
    const Text bus = BusText(state);
    const Text input = AxisText(state.input);
    const Text output = AxisText(state.output);
    if (state.externalCurve != ControlReferenceState::Set) {
        return Text::Format(TitleText, {{"Bus", bus}, {"Input", input}, {"Output", output}});
    }

    return Text::Format(ExternalTitleText,
                        {{"Bus", bus},
                         {"Input", input},
                         {"Output", output},
                         {"Curve", Text::FromValue(state.externalCurveName.View())}});
}

ControlPatchCaption::ControlPatchCaption(Allocator& allocator) noexcept
    : key_(allocator), next_(allocator) {
}

Result<bool> ControlPatchCaption::Update(const ControlPatchInputState& state) noexcept {
    next_.Clear();
    auto keyed = AppendKey(next_, state.bus, state.busName.View());
    if (keyed) {
        keyed = AppendKey(next_, state.input.state, state.input.name.View());
    }

    if (keyed) {
        keyed = AppendKey(next_, state.output.state, state.output.name.View());
    }

    if (keyed) {
        keyed = AppendKey(next_, state.externalCurve, state.externalCurveName.View());
    }

    if (!keyed) {
        return Result<bool>::Failure(keyed.Error());
    }

    const Optional<audio::ControlParameterValues> input = ValuesOf(state.input);
    const Optional<audio::ControlParameterValues> output = ValuesOf(state.output);
    if (known_ && key_.View() == next_.View() && input_ == input && output_ == output) {
        return Result<bool>::Success(false);
    }

    if (auto kept = key_.TryAssign(next_.View()); !kept) {
        return Result<bool>::Failure(kept.Error());
    }

    input_ = input;
    output_ = output;
    known_ = true;
    return Result<bool>::Success(true);
}

void ControlPatchCaption::Forget() noexcept {
    known_ = false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
