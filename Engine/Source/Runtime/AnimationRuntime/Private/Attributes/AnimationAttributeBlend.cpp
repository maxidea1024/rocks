#include "../PoseMath.h"
#include "AnimationAttributeMath.h"
#include "AnimationAttributeSetAccess.h"
#include "AnimationAttributeUnion.h"
#include <AnimationRuntime/Attributes/AnimationAttributeAccumulator.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

// 두 묶음을 합친다. combine(값, target에 있었는지, other의 속성 또는 nullptr)가 거짓이면 그 속성을
// 지운다. target에 없던 값은 기본값으로 넘긴다.
template <typename Combine>
Result<void> CombineAnimationAttributes(AnimationAttributeSet& target,
                                        const AnimationAttributeSet& other,
                                        const Combine& combine) noexcept {
    ROCKS_ASSERT(&target != &other);
    Array<AnimationAttribute>& values =
        animation_runtime_detail::AnimationAttributeSetAccess::Values(target);
    // 합칠 때 뒤에서부터 채우므로 남길 것은 끝에 모인다.
    usize first = 0;
    bool started = false;
    auto united = animation_runtime_detail::UniteWithAnimationAttributes(
        values, other.Values(),
        [&](AnimationAttribute& attribute, bool hasOwn, const AnimationAttribute* added) noexcept {
            if (!started) {
                started = true;
                first = values.Size();
            }

            if (!hasOwn) {
                attribute.mode = added->mode;
                attribute.value = DefaultAnimationAttributeValue(attribute.key.type);
            }

            if (combine(attribute, hasOwn, added)) {
                --first;
                if (&values[first] != &attribute) {
                    values[first] = Move(attribute);
                }
            }
        });
    if (!united || first == 0) {
        return united;
    }

    const usize kept = values.Size() - first;
    for (usize index = 0; index < kept; ++index) {
        values[index] = Move(values[first + index]);
    }

    // 줄이기는 실패하지 않는다.
    return values.TryResize(kept);
}

// 더할 가중을 본 번호로 받는다.
template <typename WeightOf>
Result<void> AccumulateAdditive(AnimationAttributeSet& target,
                                const AnimationAttributeSet& additive,
                                const WeightOf& weightOf) noexcept {
    return CombineAnimationAttributes(
        target, additive,
        [&](AnimationAttribute& attribute, bool hasOwn, const AnimationAttribute* delta) noexcept {
            if (delta == nullptr) {
                return true;
            }

            const float weight = weightOf(attribute.key.bone);
            if (!animation_runtime_detail::IsRelevantWeight(weight)) {
                return hasOwn;
            }

            if (!hasOwn && attribute.key.type == AnimationAttributeType::Text) {
                attribute.value = delta->value;
            } else {
                attribute.value = animation_runtime_detail::AddAnimationAttribute(
                    attribute.value, delta->value, weight);
            }

            return true;
        });
}

} // namespace

Result<void> BlendAnimationAttributes(AnimationAttributeSet& target,
                                      const AnimationAttributeSet& other, float alpha) noexcept {
    ROCKS_ASSERT(&target != &other);
    if (!animation_runtime_detail::IsRelevantWeight(alpha)) {
        return Result<void>::Success();
    }

    if (!animation_runtime_detail::IsRelevantWeight(1.0f - alpha)) {
        return target.TryAssign(other);
    }

    const double otherWeight = static_cast<double>(alpha);
    return CombineAnimationAttributes(target, other,
                                      [otherWeight](AnimationAttribute& attribute, bool hasOwn,
                                                    const AnimationAttribute* added) noexcept {
                                          AnimationAttributeAccumulator blended;
                                          if (hasOwn) {
                                              blended.Add(attribute.value, attribute.mode,
                                                          1.0 - otherWeight);
                                          }

                                          if (added != nullptr) {
                                              blended.Add(added->value, added->mode, otherWeight);
                                          }

                                          attribute.value = blended.Finish(1.0);
                                          return true;
                                      });
}

Result<void> ConvertAnimationAttributesToAdditive(AnimationAttributeSet& target,
                                                  const AnimationAttributeSet& base) noexcept {
    return CombineAnimationAttributes(
        target, base,
        [](AnimationAttribute& attribute, bool hasOwn,
           const AnimationAttribute* reference) noexcept {
            if (!hasOwn && attribute.key.type == AnimationAttributeType::Text) {
                return false;
            }

            if (reference != nullptr) {
                attribute.value = animation_runtime_detail::SubtractAnimationAttribute(
                    attribute.value, reference->value);
            }

            return true;
        });
}

void ConvertClipAnimationAttributesToAdditive(AnimationAttributeSet& target,
                                              const AnimationAttributeSet& base) noexcept {
    ROCKS_ASSERT(&target != &base);
    for (AnimationAttribute& attribute :
         animation_runtime_detail::AnimationAttributeSetAccess::Values(target)) {
        if (const AnimationAttributeValue* reference = base.Find(attribute.key)) {
            attribute.value =
                animation_runtime_detail::SubtractAnimationAttribute(attribute.value, *reference);
        }
    }
}

Result<void> AccumulateAdditiveAnimationAttributes(AnimationAttributeSet& target,
                                                   const AnimationAttributeSet& additive,
                                                   float weight) noexcept {
    ROCKS_ASSERT(&target != &additive);
    if (!animation_runtime_detail::IsRelevantWeight(weight)) {
        return Result<void>::Success();
    }

    return AccumulateAdditive(target, additive, [weight](uint16) noexcept { return weight; });
}

Result<void> AccumulateAdditiveAnimationAttributesByBone(AnimationAttributeSet& target,
                                                         const AnimationAttributeSet& additive,
                                                         Span<const float> weights) noexcept {
    return AccumulateAdditive(target, additive, [weights](uint16 bone) noexcept {
        ROCKS_ASSERT(bone < weights.Size());
        return weights[bone];
    });
}

Result<void> InterpolateAnimationAttributes(AnimationAttributeSet& target,
                                            const AnimationAttributeSet& goal,
                                            float alpha) noexcept {
    ROCKS_ASSERT(&target != &goal);
    if (!animation_runtime_detail::IsRelevantWeight(alpha)) {
        return Result<void>::Success();
    }

    if (!animation_runtime_detail::IsRelevantWeight(1.0f - alpha)) {
        return target.TryAssign(goal);
    }

    return CombineAnimationAttributes(
        target, goal,
        [alpha](AnimationAttribute& attribute, bool hasOwn,
                const AnimationAttribute* wanted) noexcept {
            const bool isPastHalf = alpha > 0.5f;
            if (attribute.key.type == AnimationAttributeType::Text &&
                !(isPastHalf ? wanted != nullptr : hasOwn)) {
                return false;
            }

            attribute.value = animation_runtime_detail::InterpolateAnimationAttribute(
                attribute.value,
                wanted != nullptr ? wanted->value
                                  : DefaultAnimationAttributeValue(attribute.key.type),
                alpha);
            return true;
        });
}

} // namespace rocks
