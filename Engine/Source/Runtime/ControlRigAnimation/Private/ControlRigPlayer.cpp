#include "ControlRigPlayer.h"

#include "ControlRigAnimationLog.h"
#include "ControlRigAnimationSettings.h"

#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/PoseBlend.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigPoseTransferOptions.h>
#include <ControlRig/RigProgram.h>
#include <ControlRigAnimation/ControlRigNodeKeys.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace control_rig_player {

constexpr const char* NoMemory = "there is not enough memory";
constexpr const char* NotConstructed = "the construction event stopped at the instruction limit";
constexpr const char* StoppedEvent = "an event stopped at the instruction limit";

Vec3d VectorOfPin(AnimationValueSlot value) noexcept {
    return Vec3d(value.Component(0), value.Component(1), value.Component(2));
}

// 회전 핀의 각도(도)다. X가 roll, Y가 pitch, Z가 yaw다(UE FRotator::MakeFromEuler).
Rotator<double> AnglesOfPin(AnimationValueSlot value) noexcept {
    const Vec3d degrees = VectorOfPin(value);
    return Rotator<double>(degrees.y, degrees.z, degrees.x);
}

bool HasNumbers(AnimationRigVariableType type) noexcept {
    return type != AnimationRigVariableType::Bool && type != AnimationRigVariableType::Int &&
           type != AnimationRigVariableType::Name;
}

// 핀의 값은 이름의 원문을 갖지 않는다. 같은 이름이면 rig의 것을 그대로 둔다.
void WriteName(AnimationValueSlot pin, const NamePool& names, Name& out) noexcept {
    if (AnimationValueSlot::FromName(out) == pin) {
        return;
    }

    const auto found = pin.FindName(names);
    out = found ? found.Value() : Name();
}

void WriteVariable(AnimationRigVariableType type, Span<const AnimationValueSlot> pins,
                   const NamePool& names, const RigValueSlot& out) noexcept {
    const AnimationValueSlot first = pins[0];
    switch (type) {
    case AnimationRigVariableType::Bool:
        out.Get<bool>() = first.AsBool();
        return;
    case AnimationRigVariableType::Int:
        out.Get<int32>() = first.AsInt();
        return;
    case AnimationRigVariableType::Float:
        out.Get<double>() = first.AsFloat();
        return;
    case AnimationRigVariableType::Name:
        WriteName(first, names, out.Get<Name>());
        return;
    case AnimationRigVariableType::Vec2:
        out.Get<Vec2d>() = Vec2d(first.Component(0), first.Component(1));
        return;
    case AnimationRigVariableType::Vec3:
        out.Get<Vec3d>() = VectorOfPin(first);
        return;
    case AnimationRigVariableType::Rotator:
        out.Get<Rotator<double>>() = AnglesOfPin(first);
        return;
    case AnimationRigVariableType::Quaternion:
        out.Get<Quatd>() = AnglesOfPin(first).ToQuaternion();
        return;
    case AnimationRigVariableType::Transform:
        out.Get<Transform3d>() = Transform3d(AnglesOfPin(pins[1]).ToQuaternion(),
                                             VectorOfPin(first), VectorOfPin(pins[2]));
        return;
    }
}

RigControlValue ControlOfPins(RigControlType type, Span<const AnimationValueSlot> pins) noexcept {
    const AnimationValueSlot first = pins[0];
    switch (type) {
    case RigControlType::Bool:
        return RigControlValue::FromBool(first.AsBool());
    case RigControlType::Int:
        return RigControlValue::FromInt(first.AsInt());
    case RigControlType::Float:
    case RigControlType::ScaleFloat:
        return RigControlValue::FromFloat(first.AsFloat());
    case RigControlType::Vec2:
        return RigControlValue::FromVec2(Vec2d(first.Component(0), first.Component(1)));
    case RigControlType::Position:
    case RigControlType::Scale:
        return RigControlValue::FromVec3(VectorOfPin(first));
    case RigControlType::Rotator:
        return RigControlValue::FromRotator(AnglesOfPin(first));
    case RigControlType::Transform:
        return RigControlValue::FromTransform(VectorOfPin(first), AnglesOfPin(pins[1]),
                                              VectorOfPin(pins[2]));
    }

    return {};
}

bool AreFinite(Span<const AnimationValueSlot> pins) noexcept {
    for (const AnimationValueSlot pin : pins) {
        if (!VectorOfPin(pin).IsFinite()) {
            return false;
        }
    }

    return true;
}

RigExecuteInput ExecuteInputOf(const ControlRigRun& run) noexcept {
    RigExecuteInput input;
    input.deltaSeconds = run.pending.deltaSeconds;
    input.worldSeconds = run.pending.worldSeconds;
    input.rigToWorld = run.rigToWorld;
    input.maxInstructions = MaxControlRigInstructions();
    input.debug = run.debug;
    input.collision = run.collision;
    return input;
}

bool IsWhole(float weight) noexcept {
    return weight >= 1.0f - ZeroAnimationBlendWeight;
}

} // namespace control_rig_player

Result<void> ControlRigPlayer::Bind(const ControlRigNodeSettings& settings,
                                    const ControlRigNodeShared& shared) noexcept {
    if (auto sized = builtPins_.TryResize(settings.pinCount); !sized) {
        return sized;
    }

    const ControlRigInstanceOptions options{.usesMeshReferencePose =
                                                settings.usesMeshReferencePose};
    serial_ = 0;
    reportedControls_ = 0;
    return rig_.Bind(shared.Rig(), shared.Bones(), options);
}

Result<ControlRigRunResult> ControlRigPlayer::Run(const ControlRigRun& run) noexcept {
    using namespace control_rig_player;
    using Ran = Result<ControlRigRunResult>;
    ControlRigRunResult result;
    if (run.pending.isReset && !rig_.Reset()) {
        result.isResetDone = false;
        result.restReason = NoMemory;
        return Ran::Success(result);
    }

    if (run.pending.isInterrupted) {
        rig_.InterruptState();
    }

    // 만들기가 변수를 읽으므로 변수를 먼저 넣고, 만들기가 컨트롤을 더할 수 있으므로 컨트롤을 나중에
    // 넣는다. 컨트롤 아래의 본은 컨트롤보다 나중에 넣어야 받은 자리에 있다(CTRD27).
    result.isRejected = !SetVariables(run);
    RigExecuteInput input = ExecuteInputOf(run);
    attributes_.Begin(run.attributes, run.attributeModes);
    input.attributes = &attributes_;
    if (!rig_.ConstructIfRequested(input)) {
        result.restReason = rig_.IsConstructionStopped() ? NotConstructed : NoMemory;
        return Ran::Success(result);
    }

    if (!FindElements(run)) {
        result.restReason = NoMemory;
        return Ran::Success(result);
    }

    result.isRejected = !SetControls(run) || result.isRejected;
    transfer_.Read(run.pose, run.bones, rig_.Hierarchy());
    ReadCurves(run);
    for (const RigEventSettings& event : run.settings.events) {
        input.deltaSeconds = event.isRepeated ? 0.0 : run.pending.deltaSeconds;
        const RigExecuteResult ran = event.event == RigEvent::Named
                                         ? rig_.Execute(event.name, input)
                                         : rig_.Execute(event.event, input);
        result.failureCount += ran.failureCount;
        if (!ran.isComplete) {
            result.restReason = StoppedEvent;
            return Ran::Success(result);
        }
    }

    if (auto written = attributes_.Finish(run.bones, run.weight); !written) {
        return Ran::Failure(written.Error());
    }

    if (run.evaluatesCurves) {
        if (auto written = WriteCurves(run, result); !written) {
            return Ran::Failure(written.Error());
        }
    }

    WritePose(run, result);
    return Ran::Success(result);
}

Result<void> ControlRigPlayer::CopyFrom(const ControlRigPlayer& source) noexcept {
    if (auto copied = rig_.CopyFrom(source.rig_); !copied) {
        return copied;
    }

    builtPins_.Clear();
    return builtPins_.TryAppend(source.builtPins_.View());
}

bool ControlRigPlayer::SetVariables(const ControlRigRun& run) noexcept {
    bool isUsable = true;
    const Span<const uint32> variables = run.shared.Variables();
    for (usize index = 0; index < variables.Size(); ++index) {
        if (variables[index] == RigProgram::NoIndex) {
            continue;
        }

        const RigVariablePinSettings& pin = run.settings.variables[index];
        const Span<const AnimationValueSlot> values =
            run.pins.Slice(pin.firstPin, RigPinCountOf(pin.type));
        if (control_rig_player::HasNumbers(pin.type) && !control_rig_player::AreFinite(values)) {
            isUsable = false;
            continue;
        }

        control_rig_player::WriteVariable(pin.type, values, rig_.Rig().program->Names(),
                                          rig_.Variable(variables[index]));
        if (pin.rebuildsRig) {
            RequestRebuild(run, pin);
        }
    }

    return isUsable;
}

void ControlRigPlayer::RequestRebuild(const ControlRigRun& run,
                                      const RigVariablePinSettings& pin) noexcept {
    for (uint32 index = pin.firstPin; index < pin.firstPin + RigPinCountOf(pin.type); ++index) {
        if (builtPins_[index] != run.pins[index]) {
            builtPins_[index] = run.pins[index];
            rig_.RequestConstruction();
        }
    }
}

Result<void> ControlRigPlayer::FindElements(const ControlRigRun& run) noexcept {
    if (serial_ == rig_.ConstructionSerial()) {
        return Result<void>::Success();
    }

    // 실패하면 다음에 다시 한다.
    serial_ = 0;
    curves_.Clear();
    const RigHierarchy& hierarchy = rig_.Hierarchy();
    RigPoseTransferOptions options;
    options.inputBones = run.settings.inputBones;
    options.outputBones = run.settings.outputBones;
    options.transfersPose = run.settings.transfersPose;
    options.resetsToInitial = run.settings.resetsToInitial;
    if (auto bound = transfer_.Bind(hierarchy, run.shared.Bones(), options); !bound) {
        return bound;
    }

    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        if (hierarchy.Kind(element) != RigElementKind::Curve) {
            continue;
        }

        RigCurve curve;
        curve.element = element;
        curve.name = hierarchy.Key(element).name;
        if (auto added = curves_.TryPushBack(curve); !added) {
            return added;
        }
    }

    serial_ = rig_.ConstructionSerial();
    return Result<void>::Success();
}

bool ControlRigPlayer::SetControls(const ControlRigRun& run) noexcept {
    static_assert(MaxControlRigPins <= 64);
    bool isUsable = true;
    uint64 bit = 1;
    for (const RigControlPinSettings& pin : run.settings.controls) {
        const uint64 own = bit;
        bit <<= 1;
        const RigControlValue value = control_rig_player::ControlOfPins(
            pin.type, run.pins.Slice(pin.firstPin, RigPinCountOf(pin.type)));
        const auto set = rig_.SetControlValue(pin.name, pin.type, value);
        if (set) {
            continue;
        }

        if (set.Error() == ErrorCode::InvalidArgument) {
            isUsable = false;
        } else if (run.reportsProblems && (reportedControls_ & own) == 0) {
            reportedControls_ |= own;
            ReportControl(pin, set.Error());
        }
    }

    return isUsable;
}

void ControlRigPlayer::ReportControl(const RigControlPinSettings& control,
                                     ErrorCode error) const noexcept {
    const auto name = rig_.Rig().program->Names().Acquire(control.name);
    Log::Warning(LogControlRigAnimation,
                 "Control rig {Asset}: the pin of control \"{Control}\" is not used: {Problem}",
                 rig_.Rig().asset, name ? name.Value().View() : StringView("?"),
                 error == ErrorCode::TypeMismatch ? "the control has another type"
                                                  : "the rig has no such control");
}

void ControlRigPlayer::ReadCurves(const ControlRigRun& run) noexcept {
    RigHierarchy& hierarchy = rig_.Hierarchy();
    for (RigCurve& curve : curves_) {
        curve.isGiven =
            run.settings.transfersCurves && run.evaluatesCurves && run.curves.Contains(curve.name);
        curve.given = curve.isGiven ? run.curves.Get(curve.name) : 0.0f;
        curve.isGiven = curve.isGiven && hierarchy.SetCurveValue(curve.element, curve.given);
        // 앞의 결과가 입력처럼 보이지 않게 한다.
        if (!curve.isGiven && (run.settings.transfersCurves || run.settings.resetsToInitial)) {
            hierarchy.ClearCurveValue(curve.element);
        }
    }
}

Result<void> ControlRigPlayer::WriteCurves(const ControlRigRun& run,
                                           ControlRigRunResult& result) noexcept {
    const RigHierarchy& hierarchy = rig_.Hierarchy();
    const bool isWhole = control_rig_player::IsWhole(run.weight);
    for (const RigCurve& curve : curves_) {
        const bool hasValue = hierarchy.HasCurveValue(curve.element);
        const double value = hierarchy.CurveValue(curve.element);
        if (math::Abs(value) > NumericLimits<float>::Max()) {
            result.isRejected = true;
            continue;
        }

        float written = static_cast<float>(value);
        if (hasValue ? curve.isGiven && written == curve.given : !curve.isGiven) {
            continue;
        }

        if (!hasValue && isWhole) {
            run.curves.Remove(curve.name);
            continue;
        }

        if (!isWhole) {
            written = math::Lerp(run.curves.Get(curve.name), written, run.weight);
        }

        if (auto set = run.curves.TrySet(curve.name, written); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

void ControlRigPlayer::WritePose(const ControlRigRun& run, ControlRigRunResult& result) noexcept {
    const bool isWhole = control_rig_player::IsWhole(run.weight);
    const Span<Transform3f> target = isWhole ? run.pose : run.work;
    if (!isWhole) {
        for (const uint16 bone : run.bones) {
            target[bone] = run.pose[bone];
        }
    }

    bool isRejected = false;
    const Span<const uint16> changed =
        transfer_.Write(rig_.Hierarchy(), run.bones, target, isRejected);
    result.isRejected = result.isRejected || isRejected;
    result.changedBoneCount = static_cast<uint32>(changed.Size());
    if (!isWhole) {
        BlendTwoPoses(run.pose, target, 1.0f - run.weight, changed, run.pose);
    }
}

} // namespace rocks
