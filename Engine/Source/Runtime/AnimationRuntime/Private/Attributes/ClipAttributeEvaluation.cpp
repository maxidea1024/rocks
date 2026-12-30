#include "../AdditiveBase.h"
#include "AnimationAttributeMath.h"
#include "AnimationAttributeSetAccess.h"
#include <Animation/ClipPlaybackAttribute.h>
#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

AnimationAttributeValue ReadClipAttributeKey(const ClipPlaybackAttribute& attribute,
                                             usize key) noexcept {
    const auto number = [&](usize stride, usize at) noexcept {
        return attribute.numbers[key * stride + at];
    };
    switch (attribute.type) {
    case AnimationAttributeType::Float:
        break;
    case AnimationAttributeType::Int:
        return attribute.integers[key];
    case AnimationAttributeType::Vector:
        return Vec3(number(3, 0), number(3, 1), number(3, 2));
    case AnimationAttributeType::Quaternion:
        return Quat(number(4, 0), number(4, 1), number(4, 2), number(4, 3));
    case AnimationAttributeType::Transform:
        return Transform3f(Quat(number(10, 3), number(10, 4), number(10, 5), number(10, 6)),
                           Vec3(number(10, 0), number(10, 1), number(10, 2)),
                           Vec3(number(10, 7), number(10, 8), number(10, 9)));
    case AnimationAttributeType::Text:
        return attribute.texts[key];
    }

    return number(1, 0);
}

AnimationAttributeValue EvaluateClipAttribute(const ClipPlaybackAttribute& attribute,
                                              float time) noexcept {
    const Span<const float> times = attribute.times.View();
    // time보다 늦은 첫 키다.
    const usize next = algo::UpperBound(times, time);
    if (next == 0) {
        return ReadClipAttributeKey(attribute, 0);
    }

    const usize key = next - 1;
    if (next == times.Size() || attribute.type == AnimationAttributeType::Int ||
        attribute.type == AnimationAttributeType::Text) {
        return ReadClipAttributeKey(attribute, key);
    }

    const float alpha = (time - times[key]) / (times[next] - times[key]);
    return animation_runtime_detail::InterpolateAnimationAttribute(
        ReadClipAttributeKey(attribute, key), ReadClipAttributeKey(attribute, next), alpha);
}

} // namespace

Result<void> EvaluateClipAttributes(const ClipBinding& binding, const ClipPlayback& playback,
                                    const RequiredBones& required, double seconds,
                                    AnimationAttributeSet& out) noexcept {
    const Span<const ClipAttributeBinding> bound = binding.Attributes();
    Array<AnimationAttribute>& values =
        animation_runtime_detail::AnimationAttributeSetAccess::Values(out);
    if (auto reserved = values.TryEnsureCapacity(bound.Size()); !reserved) {
        return reserved;
    }

    values.Clear();
    const float time = static_cast<float>(seconds);
    // 연결이 열쇠의 순서로 정렬해 두었다.
    for (const ClipAttributeBinding& entry : bound) {
        ROCKS_ASSERT(entry.attribute < playback.attributes.Size());
        if (!required.Contains(entry.bone)) {
            continue;
        }

        const ClipPlaybackAttribute& source = playback.attributes[entry.attribute];
        AnimationAttribute attribute;
        attribute.key = {entry.bone, source.name, source.type};
        attribute.value = EvaluateClipAttribute(source, time);
        // 자리를 미리 잡았으므로 실패하지 않는다.
        (void)values.TryPushBack(Move(attribute));
    }

    return Result<void>::Success();
}

Result<void> EvaluateAdditiveClipAttributes(const ClipBinding& binding,
                                            const ClipPlayback& playback,
                                            const RequiredBones& required, double seconds,
                                            const AdditiveClipInput& input,
                                            AnimationAttributeSet& out,
                                            AnimationAttributeSet& baseScratch) noexcept {
    ROCKS_ASSERT(input.type != AdditiveType::None);
    ROCKS_ASSERT(&out != &baseScratch);
    if (!IsValidAdditive(input)) {
        out.Clear();
        return Result<void>::Success();
    }

    if (auto evaluated = EvaluateClipAttributes(binding, playback, required, seconds, out);
        !evaluated || out.IsEmpty() || input.basePose == AdditiveBasePose::RefPose) {
        return evaluated;
    }

    const bool localFrame = input.basePose == AdditiveBasePose::LocalFrame;
    const double baseSeconds =
        animation_runtime_detail::AdditiveBaseSeconds(input, playback, seconds);
    if (auto evaluated = EvaluateClipAttributes(localFrame ? binding : *input.baseBinding,
                                                localFrame ? playback : *input.basePlayback,
                                                required, baseSeconds, baseScratch);
        !evaluated) {
        return evaluated;
    }

    ConvertClipAnimationAttributesToAdditive(out, baseScratch);
    return Result<void>::Success();
}

Result<void> EvaluateSharedAnimationClipAttributes(const RequiredBones& required,
                                                   Span<const SharedAnimationClip> clips,
                                                   Span<const ClipBinding> bindings, uint32 clip,
                                                   double seconds,
                                                   const AnimationAttributeBlendModeTable* modes,
                                                   AnimationAttributeSet& out,
                                                   AnimationAttributeSet& baseScratch) noexcept {
    ROCKS_ASSERT(clip < clips.Size() && bindings.Size() == clips.Size());
    const AnimationClipData& data = *clips[clip].data;
    auto evaluated =
        data.additiveType == AdditiveType::None
            ? EvaluateClipAttributes(bindings[clip], data.playback, required, seconds, out)
            : EvaluateAdditiveClipAttributes(
                  bindings[clip], data.playback, required, seconds,
                  SharedAnimationClipAdditiveInput(clips, bindings, clip), out, baseScratch);
    if (evaluated && modes != nullptr) {
        modes->ApplyTo(out);
    }

    return evaluated;
}

} // namespace rocks
