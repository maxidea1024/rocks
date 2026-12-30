#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>

namespace rocks {

static_assert(AnimationAttributeValue::Count == AnimationAttributeTypeCount);
static_assert(AnimationAttributeValue::IndexOf<float> ==
              static_cast<usize>(AnimationAttributeType::Float));
static_assert(AnimationAttributeValue::IndexOf<int32> ==
              static_cast<usize>(AnimationAttributeType::Int));
static_assert(AnimationAttributeValue::IndexOf<Vec3> ==
              static_cast<usize>(AnimationAttributeType::Vector));
static_assert(AnimationAttributeValue::IndexOf<Quat> ==
              static_cast<usize>(AnimationAttributeType::Quaternion));
static_assert(AnimationAttributeValue::IndexOf<Transform3f> ==
              static_cast<usize>(AnimationAttributeType::Transform));
static_assert(AnimationAttributeValue::IndexOf<AnimationAttributeText> ==
              static_cast<usize>(AnimationAttributeType::Text));

namespace {

StringView AnimationAttributeTextView(const AnimationAttributeText& text) noexcept {
    return text ? text->View() : StringView();
}

} // namespace

AnimationAttributeValue DefaultAnimationAttributeValue(AnimationAttributeType type) noexcept {
    switch (type) {
    case AnimationAttributeType::Float:
        break;
    case AnimationAttributeType::Int:
        return int32{0};
    case AnimationAttributeType::Vector:
        return Vec3::Zero();
    case AnimationAttributeType::Quaternion:
        return Quat::Identity();
    case AnimationAttributeType::Transform:
        return Transform3f(Quat::Identity(), Vec3::Zero(), Vec3::One());
    case AnimationAttributeType::Text:
        return AnimationAttributeText();
    }

    return 0.0f;
}

bool IsSameAnimationAttributeValue(const AnimationAttributeValue& left,
                                   const AnimationAttributeValue& right) noexcept {
    if (left.Index() != right.Index()) {
        return false;
    }

    switch (AnimationAttributeTypeOf(left)) {
    case AnimationAttributeType::Float:
        return left.Get<float>() == right.Get<float>();
    case AnimationAttributeType::Int:
        return left.Get<int32>() == right.Get<int32>();
    case AnimationAttributeType::Vector:
        return left.Get<Vec3>() == right.Get<Vec3>();
    case AnimationAttributeType::Quaternion:
        return left.Get<Quat>() == right.Get<Quat>();
    case AnimationAttributeType::Transform: {
        const Transform3f& first = left.Get<Transform3f>();
        const Transform3f& second = right.Get<Transform3f>();
        return first.rotation == second.rotation && first.translation == second.translation &&
               first.scale == second.scale;
    }
    case AnimationAttributeType::Text:
        break;
    }

    return AnimationAttributeTextView(left.Get<AnimationAttributeText>()) ==
           AnimationAttributeTextView(right.Get<AnimationAttributeText>());
}

} // namespace rocks
