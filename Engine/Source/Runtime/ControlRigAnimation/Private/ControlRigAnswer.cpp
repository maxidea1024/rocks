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

// 본의 목록을 앞에서부터 한 번만 지나며 찾는다. bones는 오름차순이고, 묻는 본도 오름차순이다.
struct BoneCursor {
    Span<const uint16> bones;
    usize next = 0;

    bool Contains(uint16 bone) noexcept {
        while (next < bones.Size() && bones[next] < bone) {
            ++next;
        }

        return next < bones.Size() && bones[next] == bone;
    }
};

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
                                         Span<const Transform3f> pose, const CurveSet& curves,
                                         const AnimationAttributeSet& attributes) noexcept {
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

    if (auto copied = control_rig_answer::Copy(curves, inputCurves_); !copied) {
        return copied;
    }

    return inputAttributes_.TryAssign(attributes);
}

void ControlRigAnswer::KeepOutput(Span<const Transform3f> pose, const CurveSet& curves,
                                  const AnimationAttributeSet& attributes) noexcept {
    for (usize bone = 0; bone < bones_.Size(); ++bone) {
        if (bones_[bone]) {
            output_[bone] = pose[bone];
        }
    }

    isKnown_ = control_rig_answer::Copy(curves, outputCurves_).IsOk() &&
               outputAttributes_.TryAssign(attributes).IsOk();
}

bool ControlRigAnswer::IsSameInput(const Transform3d& place, Span<const uint16> bones,
                                   Span<const Transform3f> pose, const CurveSet& curves,
                                   const AnimationAttributeSet& attributes) const noexcept {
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

    return IsSameInputAttributes(bones, attributes);
}

bool ControlRigAnswer::IsSameInputAttributes(
    Span<const uint16> bones, const AnimationAttributeSet& attributes) const noexcept {
    // rig는 속성이 있는지도 읽는다. 한쪽에만 있어도 다른 입력이다.
    control_rig_answer::BoneCursor asked{bones};
    for (const AnimationAttribute& attribute : inputAttributes_.Values()) {
        if (!bones_[attribute.key.bone] || !asked.Contains(attribute.key.bone)) {
            continue;
        }

        const AnimationAttributeValue* const given = attributes.Find(attribute.key);
        if (given == nullptr || !IsSameAnimationAttributeValue(*given, attribute.value)) {
            return false;
        }
    }

    asked.next = 0;
    for (const AnimationAttribute& attribute : attributes.Values()) {
        if (bones_[attribute.key.bone] && asked.Contains(attribute.key.bone) &&
            inputAttributes_.Find(attribute.key) == nullptr) {
            return false;
        }
    }

    return true;
}

Result<bool> ControlRigAnswer::Give(const Transform3d& place, Span<const uint16> bones,
                                    Span<Transform3f> pose, CurveSet& curves,
                                    AnimationAttributeSet& attributes,
                                    bool evaluatesCurves) const noexcept {
    if (!IsSameInput(place, bones, pose, curves, attributes)) {
        return Result<bool>::Success(false);
    }

    for (const uint16 bone : bones) {
        if (bones_[bone]) {
            pose[bone] = output_[bone];
        }
    }

    // rig는 속성을 지우지 않으므로 결과에 있는 것만 옮긴다. 묻지 않은 본의 것은 뺀다.
    control_rig_answer::BoneCursor asked{bones};
    for (const AnimationAttribute& attribute : outputAttributes_.Values()) {
        if (!asked.Contains(attribute.key.bone)) {
            continue;
        }

        if (auto set = attributes.TrySet(attribute.key.bone, attribute.key.name, attribute.value,
                                         attribute.mode);
            !set) {
            return Result<bool>::Failure(set.Error());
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
