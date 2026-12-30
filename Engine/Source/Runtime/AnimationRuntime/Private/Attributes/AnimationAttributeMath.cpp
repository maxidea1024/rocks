#include "AnimationAttributeMath.h"
#include "../PoseMath.h"
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks::animation_runtime_detail {

namespace {

Quat SubtractRotation(const Quat& value, const Quat& base) noexcept {
    return NormalizeOrIdentity(value * base.Conjugate());
}

// 단위 회전에서 delta로 weight만큼 간 회전을 value의 앞에 곱한다.
Quat AddRotation(const Quat& value, const Quat& delta, float weight) noexcept {
    if (IsFullWeight(weight)) {
        return NormalizeOrIdentity(delta * value);
    }

    const float identity = (delta.w >= 0.0f ? 1.0f : -1.0f) * (1.0f - weight);
    const Quat partial = NormalizeOrIdentity(
        Quat(delta.x * weight, delta.y * weight, delta.z * weight, delta.w * weight + identity));
    return NormalizeOrIdentity(partial * value);
}

// 가까운 쪽으로 간다.
Quat InterpolateRotation(const Quat& from, const Quat& to, float alpha) noexcept {
    const float dot = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
    const float left = 1.0f - alpha;
    const float right = dot >= 0.0f ? alpha : -alpha;
    return NormalizeOrIdentity(Quat(from.x * left + to.x * right, from.y * left + to.y * right,
                                    from.z * left + to.z * right, from.w * left + to.w * right));
}

} // namespace

int32 RoundToAnimationAttributeInt(double value) noexcept {
    const double rounded = math::Round(value);
    if (!(rounded > static_cast<double>(NumericLimits<int32>::Min()))) {
        return NumericLimits<int32>::Min();
    }

    if (rounded >= static_cast<double>(NumericLimits<int32>::Max())) {
        return NumericLimits<int32>::Max();
    }

    return static_cast<int32>(rounded);
}

AnimationAttributeValue SubtractAnimationAttribute(const AnimationAttributeValue& value,
                                                   const AnimationAttributeValue& base) noexcept {
    ROCKS_ASSERT(value.Index() == base.Index());
    switch (AnimationAttributeTypeOf(value)) {
    case AnimationAttributeType::Float:
        return value.Get<float>() - base.Get<float>();
    case AnimationAttributeType::Int:
        return RoundToAnimationAttributeInt(static_cast<double>(value.Get<int32>()) -
                                            static_cast<double>(base.Get<int32>()));
    case AnimationAttributeType::Vector:
        return value.Get<Vec3>() - base.Get<Vec3>();
    case AnimationAttributeType::Quaternion:
        return SubtractRotation(value.Get<Quat>(), base.Get<Quat>());
    case AnimationAttributeType::Transform: {
        const Transform3f& own = value.Get<Transform3f>();
        const Transform3f& reference = base.Get<Transform3f>();
        return Transform3f(SubtractRotation(own.rotation, reference.rotation),
                           own.translation - reference.translation,
                           Vec3(own.scale.x * SafeScaleReciprocal(reference.scale.x),
                                own.scale.y * SafeScaleReciprocal(reference.scale.y),
                                own.scale.z * SafeScaleReciprocal(reference.scale.z)));
    }
    case AnimationAttributeType::Text:
        break;
    }

    return value;
}

AnimationAttributeValue AddAnimationAttribute(const AnimationAttributeValue& value,
                                              const AnimationAttributeValue& delta,
                                              float weight) noexcept {
    ROCKS_ASSERT(value.Index() == delta.Index());
    switch (AnimationAttributeTypeOf(value)) {
    case AnimationAttributeType::Float:
        return value.Get<float>() + delta.Get<float>() * weight;
    case AnimationAttributeType::Int:
        return RoundToAnimationAttributeInt(static_cast<double>(value.Get<int32>()) +
                                            static_cast<double>(delta.Get<int32>()) *
                                                static_cast<double>(weight));
    case AnimationAttributeType::Vector:
        return value.Get<Vec3>() + delta.Get<Vec3>() * weight;
    case AnimationAttributeType::Quaternion:
        return AddRotation(value.Get<Quat>(), delta.Get<Quat>(), weight);
    case AnimationAttributeType::Transform: {
        const Transform3f& own = value.Get<Transform3f>();
        const Transform3f& change = delta.Get<Transform3f>();
        return Transform3f(AddRotation(own.rotation, change.rotation, weight),
                           own.translation + change.translation * weight,
                           own.scale * (Vec3::One() + (change.scale - Vec3::One()) * weight));
    }
    case AnimationAttributeType::Text:
        break;
    }

    return weight > 0.5f ? delta : value;
}

AnimationAttributeValue InterpolateAnimationAttribute(const AnimationAttributeValue& from,
                                                      const AnimationAttributeValue& to,
                                                      float alpha) noexcept {
    ROCKS_ASSERT(from.Index() == to.Index());
    switch (AnimationAttributeTypeOf(from)) {
    case AnimationAttributeType::Float: {
        const float start = from.Get<float>();
        return start + (to.Get<float>() - start) * alpha;
    }
    case AnimationAttributeType::Vector: {
        const Vec3& start = from.Get<Vec3>();
        return start + (to.Get<Vec3>() - start) * alpha;
    }
    case AnimationAttributeType::Quaternion:
        return InterpolateRotation(from.Get<Quat>(), to.Get<Quat>(), alpha);
    case AnimationAttributeType::Transform: {
        const Transform3f& start = from.Get<Transform3f>();
        const Transform3f& end = to.Get<Transform3f>();
        return Transform3f(InterpolateRotation(start.rotation, end.rotation, alpha),
                           start.translation + (end.translation - start.translation) * alpha,
                           start.scale + (end.scale - start.scale) * alpha);
    }
    case AnimationAttributeType::Int:
    case AnimationAttributeType::Text:
        break;
    }

    return alpha > 0.5f ? to : from;
}

} // namespace rocks::animation_runtime_detail
