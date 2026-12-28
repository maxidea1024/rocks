#include "ControlRigAnswer.h"

#include <Core/Assert.h>
#include <Platform/Memory.h>

namespace rocks {

namespace control_rig_answer {

template <typename T>
bool IsSameBits(const T& left, const T& right) noexcept {
    return platform::MemoryEquals(&left, &right, sizeof(T));
}

static_assert(sizeof(Transform3f) == 10 * sizeof(float) &&
              sizeof(Transform3d) == 10 * sizeof(double));

Result<void> Copy(const CurveSet& from, CurveSet& to) noexcept {
    to.Clear();
    for (const CurveValue& curve : from.Values()) {
        if (auto set = to.TrySet(curve.name, curve.value); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace control_rig_answer

Result<void> ControlRigAnswer::Create(uint32 boneCount) noexcept {
    if (auto sized = bones_.TryResize(boneCount); !sized) {
        return sized;
    }

    if (auto sized = input_.TryResize(boneCount); !sized) {
        return sized;
    }

    return output_.TryResize(boneCount);
}

Result<void> ControlRigAnswer::KeepInput(const Transform3d& place, Span<const uint16> bones,
                                         Span<const Transform3f> pose,
                                         const CurveSet& curves) noexcept {
    ROCKS_ASSERT(pose.Size() == input_.Size());
    isKnown_ = false;
    place_ = place;
    for (bool& isKept : bones_) {
        isKept = false;
    }

    for (const uint16 bone : bones) {
        bones_[bone] = true;
        input_[bone] = pose[bone];
    }

    return control_rig_answer::Copy(curves, inputCurves_);
}

void ControlRigAnswer::KeepOutput(Span<const Transform3f> pose, const CurveSet& curves) noexcept {
    for (usize bone = 0; bone < bones_.Size(); ++bone) {
        if (bones_[bone]) {
            output_[bone] = pose[bone];
        }
    }

    isKnown_ = control_rig_answer::Copy(curves, outputCurves_).IsOk();
}

bool ControlRigAnswer::IsSameInput(const Transform3d& place, Span<const uint16> bones,
                                   Span<const Transform3f> pose,
                                   const CurveSet& curves) const noexcept {
    using control_rig_answer::IsSameBits;
    if (!isKnown_ || !IsSameBits(place, place_)) {
        return false;
    }

    for (const uint16 bone : bones) {
        if (bones_[bone] && !IsSameBits(pose[bone], input_[bone])) {
            return false;
        }
    }

    for (const CurveValue& curve : inputCurves_.Values()) {
        if (curves.Contains(curve.name) && !IsSameBits(curves.Get(curve.name), curve.value)) {
            return false;
        }
    }

    return true;
}

Result<bool> ControlRigAnswer::Give(const Transform3d& place, Span<const uint16> bones,
                                    Span<Transform3f> pose, CurveSet& curves,
                                    bool evaluatesCurves) const noexcept {
    if (!IsSameInput(place, bones, pose, curves)) {
        return Result<bool>::Success(false);
    }

    for (const uint16 bone : bones) {
        if (bones_[bone]) {
            pose[bone] = output_[bone];
        }
    }

    if (!evaluatesCurves) {
        return Result<bool>::Success(true);
    }

    for (const CurveValue& curve : inputCurves_.Values()) {
        if (!outputCurves_.Contains(curve.name)) {
            curves.Remove(curve.name);
        }
    }

    for (const CurveValue& curve : outputCurves_.Values()) {
        if (auto set = curves.TrySet(curve.name, curve.value); !set) {
            return Result<bool>::Failure(set.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
