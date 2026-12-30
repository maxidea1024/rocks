#include "ControlRigAttributes.h"

#include <Animation/AnimationAttributeType.h>
#include <AnimationRuntime/Attributes/AnimationAttributeAccumulator.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <ControlRig/RigValueType.h>
#include <Core/Assert.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>

namespace rocks {

namespace control_rig_attributes {

AnimationAttributeType TypeOfPin(RigValueType type) noexcept {
    switch (type) {
    case RigValueType::Int:
        return AnimationAttributeType::Int;
    case RigValueType::Vec3:
        return AnimationAttributeType::Vector;
    case RigValueType::Quaternion:
        return AnimationAttributeType::Quaternion;
    case RigValueType::Transform:
        return AnimationAttributeType::Transform;
    default:
        ROCKS_ASSERT(type == RigValueType::Float);
        return AnimationAttributeType::Float;
    }
}

AnimationAttributeKey KeyOf(uint32 bone, Name name, AnimationAttributeType type) noexcept {
    return {static_cast<uint16>(bone), name, type};
}

Vec3 ToFloats(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Quat ToFloats(const Quatd& value) noexcept {
    return Quat(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z), static_cast<float>(value.w));
}

Vec3d ToDoubles(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

Quatd ToDoubles(const Quat& value) noexcept {
    return Quatd(value.x, value.y, value.z, value.w);
}

AnimationAttributeValue ValueOfPin(const RigValueView& value) noexcept {
    switch (TypeOfPin(value.Type())) {
    case AnimationAttributeType::Int:
        return value.Get<int32>();
    case AnimationAttributeType::Vector:
        return ToFloats(value.Get<Vec3d>());
    case AnimationAttributeType::Quaternion:
        return ToFloats(value.Get<Quatd>());
    case AnimationAttributeType::Transform:
        return value.Get<Transform3d>().RoundToTransform3f();
    default:
        return static_cast<float>(value.Get<double>());
    }
}

StringView TextOf(const AnimationAttributeText& text) noexcept {
    return text ? text->View() : StringView();
}

bool IsText(const AnimationAttributeValue* value, StringView text) noexcept {
    return value != nullptr && TextOf(value->Get<AnimationAttributeText>()) == text;
}

} // namespace control_rig_attributes

void ControlRigAttributes::Begin(AnimationAttributeSet& pose,
                                 const AnimationAttributeBlendModeTable* modes) noexcept {
    pose_ = &pose;
    modes_ = modes;
    if (hasWork_) {
        AnimationAttributeSet written = Move(work_);
        work_ = Move(previous_);
        previous_ = Move(written);
        hasWork_ = false;
    }
}

Result<void> ControlRigAttributes::Finish(Span<const uint16> bones, float weight) noexcept {
    if (!hasWork_) {
        return Result<void>::Success();
    }

    // 작업 사본에는 입력의 열쇠가 모두 있다. 자리를 미리 잡으므로 뒤에서는 실패하지 않는다.
    if (auto reserved = pose_->TryReserve(work_.Size()); !reserved) {
        return reserved;
    }

    const bool isWhole = weight >= 1.0f - ZeroAnimationBlendWeight;
    usize place = 0;
    for (const AnimationAttribute& written : work_.Values()) {
        while (place < bones.Size() && bones[place] < written.key.bone) {
            ++place;
        }

        if (place == bones.Size()) {
            break;
        }

        const AnimationAttributeValue* const given = pose_->Find(written.key);
        const bool isChanged =
            given == nullptr || !IsSameAnimationAttributeValue(written.value, *given);
        if (bones[place] != written.key.bone || !isChanged) {
            continue;
        }

        AnimationAttributeValue value = written.value;
        if (!isWhole) {
            AnimationAttributeAccumulator blended;
            if (given != nullptr) {
                blended.Add(*given, written.mode, 1.0 - static_cast<double>(weight));
            }

            blended.Add(written.value, written.mode, weight);
            value = blended.Finish(1.0);
        }

        (void)pose_->TrySet(written.key.bone, written.key.name, value, written.mode);
    }

    return Result<void>::Success();
}

bool ControlRigAttributes::Read(uint32 bone, Name name, const RigValueSlot& value) const noexcept {
    using namespace control_rig_attributes;
    const AnimationAttributeType type = TypeOfPin(value.Type());
    const AnimationAttributeValue* const found = Current().Find(KeyOf(bone, name, type));
    if (found == nullptr) {
        return false;
    }

    switch (type) {
    case AnimationAttributeType::Int:
        value.Get<int32>() = found->Get<int32>();
        break;
    case AnimationAttributeType::Vector:
        value.Get<Vec3d>() = ToDoubles(found->Get<Vec3>());
        break;
    case AnimationAttributeType::Quaternion:
        value.Get<Quatd>() = ToDoubles(found->Get<Quat>());
        break;
    case AnimationAttributeType::Transform:
        value.Get<Transform3d>() = found->Get<Transform3f>().ToTransform3d();
        break;
    default:
        value.Get<double>() = found->Get<float>();
        break;
    }

    return true;
}

bool ControlRigAttributes::ReadText(uint32 bone, Name name, StringView& text) const noexcept {
    using namespace control_rig_attributes;
    const AnimationAttributeValue* const found =
        Current().Find(KeyOf(bone, name, AnimationAttributeType::Text));
    if (found == nullptr) {
        return false;
    }

    text = TextOf(found->Get<AnimationAttributeText>());
    return true;
}

Result<void> ControlRigAttributes::Write(uint32 bone, Name name,
                                         const RigValueView& value) noexcept {
    return Set(bone, name, control_rig_attributes::ValueOfPin(value));
}

Result<void> ControlRigAttributes::WriteText(uint32 bone, Name name, StringView text) noexcept {
    using namespace control_rig_attributes;
    const AnimationAttributeKey key = KeyOf(bone, name, AnimationAttributeType::Text);
    if (const AnimationAttributeValue* const found = Current().Find(key); IsText(found, text)) {
        return Result<void>::Success();
    }

    if (const AnimationAttributeValue* const found = previous_.Find(key); IsText(found, text)) {
        return Set(bone, name, *found);
    }

    if (text.IsEmpty()) {
        return Set(bone, name, AnimationAttributeText());
    }

    String copied(*allocator_);
    if (auto assigned = copied.TryAssign(text); !assigned) {
        return assigned;
    }

    auto shared = SharedPtr<String>::TryMake(*allocator_, Move(copied));
    return shared ? Set(bone, name, AnimationAttributeText(Move(shared.Value())))
                  : Result<void>::Failure(shared.Error());
}

Result<void> ControlRigAttributes::Set(uint32 bone, Name name,
                                       const AnimationAttributeValue& value) noexcept {
    if (!hasWork_) {
        if (auto copied = work_.TryAssign(*pose_); !copied) {
            return copied;
        }

        hasWork_ = true;
    }

    return work_.TrySet(static_cast<uint16>(bone), name, value,
                        modes_ != nullptr ? modes_->ModeOf(name)
                                          : AnimationAttributeBlendMode::Blend);
}

} // namespace rocks
