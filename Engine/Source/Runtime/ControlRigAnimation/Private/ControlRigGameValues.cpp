#include "ControlRigGameValues.h"

#include "ControlRigAnimationLog.h"
#include "ControlRigVariableWriter.h"

#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigValueTraits.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>

namespace rocks::detail {

namespace control_rig_game_values {

void ReportUnused(const ControlRigInstance& rig, Name name, StringView kind,
                  ErrorCode error) noexcept {
    const auto text = rig.Rig().program->Names().Acquire(name);
    Log::Warning(LogControlRigAnimation,
                 "Control rig {Asset}: the value given to {Kind} \"{Name}\" is dropped: {Error}",
                 rig.Rig().asset, kind, text ? text.Value().View() : StringView("?"),
                 ErrorCodeName(error));
}

} // namespace control_rig_game_values

void ControlRigGameValues::UseRig(const AssetId& rig) noexcept {
    if (rig_ != rig) {
        rig_ = rig;
        controls_.Clear();
        variables_.Clear();
    }
}

Result<void> ControlRigGameValues::KeepControl(Name name, RigControlType type,
                                               const RigControlValue& value,
                                               bool isWaiting) noexcept {
    const Control kept{name, type, value, isWaiting};
    for (Control& control : controls_) {
        if (control.name == name) {
            control = kept;
            return Result<void>::Success();
        }
    }

    return controls_.TryPushBack(kept);
}

Result<void> ControlRigGameValues::KeepVariable(Name name, const RigValueView& value) noexcept {
    // 매 프레임 바꾸는 값은 앞의 자리를 다시 쓴다.
    for (Variable& variable : variables_) {
        if (variable.name == name && variable.isArray == value.IsArray() &&
            variable.value.Type() == value.Type()) {
            if (value.IsArray()) {
                return variable.value.CopyFrom(value.AsArray());
            }

            platform::MemoryCopy(variable.value.At(0), value.Data(),
                                 RigValueLayoutOf(value.Type()).size);
            return Result<void>::Success();
        }
    }

    RigArray stored(value.Type(), variables_.GetAllocator());
    if (auto copied = value.IsArray() ? stored.CopyFrom(value.AsArray()) : stored.Resize(1);
        !copied) {
        return copied;
    }

    if (!value.IsArray()) {
        platform::MemoryCopy(stored.At(0), value.Data(), RigValueLayoutOf(value.Type()).size);
    }

    Variable made(name, Move(stored), value.IsArray());
    for (Variable& variable : variables_) {
        if (variable.name == name) {
            variable = Move(made);
            return Result<void>::Success();
        }
    }

    return variables_.TryPushBack(Move(made));
}

Result<void> ControlRigGameValues::WriteVariables(ControlRigInstance& rig) noexcept {
    for (Control& control : controls_) {
        control.isWaiting = true;
    }

    for (usize index = 0; index < variables_.Size();) {
        const Variable& variable = variables_[index];
        const uint32 found = rig.FindVariable(variable.name);
        ErrorCode error = ErrorCode::NotFound;
        if (found != RigProgram::NoIndex) {
            if (rig.Rig().program->Variables()[found].isPublic) {
                const auto written = WriteRigVariable(variable.View(), rig.Variable(found));
                error = written ? ErrorCode::None : written.Error();
            } else {
                error = ErrorCode::Unsupported;
            }
        }

        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        if (error == ErrorCode::None) {
            ++index;
            continue;
        }

        control_rig_game_values::ReportUnused(rig, variable.name, "variable", error);
        (void)variables_.TryRemoveAt(index);
    }

    return Result<void>::Success();
}

bool ControlRigGameValues::WriteControl(ControlRigInstance& rig, const Control& control) noexcept {
    const RigHierarchy& hierarchy = rig.Hierarchy();
    const uint32 element = hierarchy.Find({RigElementKind::Control, control.name});
    if (element == RigHierarchy::NoElement) {
        return false;
    }

    const RigControlType type = hierarchy.ControlSettings(element).type;
    return FitsRigControl(control.type, type) &&
           rig.SetControlValue(control.name, type, control.value).IsOk();
}

void ControlRigGameValues::WriteControls(ControlRigInstance& rig) noexcept {
    for (usize index = 0; index < controls_.Size();) {
        Control& control = controls_[index];
        if (!control.isWaiting || WriteControl(rig, control)) {
            control.isWaiting = false;
            ++index;
            continue;
        }

        const bool isKnown = rig.Hierarchy().Find({RigElementKind::Control, control.name}) !=
                             RigHierarchy::NoElement;
        control_rig_game_values::ReportUnused(
            rig, control.name, "control", isKnown ? ErrorCode::TypeMismatch : ErrorCode::NotFound);
        (void)controls_.TryRemoveAt(index);
    }
}

} // namespace rocks::detail
