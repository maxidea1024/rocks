#include "PoseMath.h"
#include <AnimationRuntime/PoseBlend.h>
#include <Core/Assert.h>

namespace rocks {

using animation_runtime_detail::AccumulateShortestRotation;
using animation_runtime_detail::OverwriteWeighted;

void BlendPoses(Span<const Span<const Transform3f>> poses, Span<const float> weights,
                Span<const uint16> bones, Span<Transform3f> out) noexcept {
    ROCKS_ASSERT(!poses.IsEmpty() && poses.Size() == weights.Size());
    for (const Span<const Transform3f>& pose : poses) {
        ROCKS_ASSERT(pose.Size() == out.Size());
    }

    const bool normalize = poses.Size() > 1;
    for (const uint16 bone : bones) {
        Transform3f value = OverwriteWeighted(poses[0][bone], weights[0]);
        for (usize index = 1; index < poses.Size(); ++index) {
            AccumulateShortestRotation(value, poses[index][bone], weights[index]);
        }

        if (normalize) {
            value.rotation = animation_runtime_detail::NormalizeOrIdentity(value.rotation);
        }

        out[bone] = value;
    }
}

void BlendPosesByBone(Span<const Span<const Transform3f>> poses,
                      Span<const Span<const float>> weights, Span<const uint16> bones,
                      Span<Transform3f> out) noexcept {
    ROCKS_ASSERT(!poses.IsEmpty() && poses.Size() == weights.Size());
    for (usize index = 0; index < poses.Size(); ++index) {
        ROCKS_ASSERT(poses[index].Size() == out.Size() && weights[index].Size() == out.Size());
    }

    for (const uint16 bone : bones) {
        Transform3f value = OverwriteWeighted(poses[0][bone], weights[0][bone]);
        for (usize index = 1; index < poses.Size(); ++index) {
            AccumulateShortestRotation(value, poses[index][bone], weights[index][bone]);
        }

        value.rotation = animation_runtime_detail::NormalizeOrIdentity(value.rotation);
        out[bone] = value;
    }
}

void BlendTwoPoses(Span<const Transform3f> first, Span<const Transform3f> second,
                   float weightOfFirst, Span<const uint16> bones, Span<Transform3f> out) noexcept {
    ROCKS_ASSERT(first.Size() == out.Size() && second.Size() == out.Size());
    const float weightOfSecond = 1.0f - weightOfFirst;
    for (const uint16 bone : bones) {
        Transform3f value = OverwriteWeighted(first[bone], weightOfFirst);
        AccumulateShortestRotation(value, second[bone], weightOfSecond);
        value.rotation = animation_runtime_detail::NormalizeOrIdentity(value.rotation);
        out[bone] = value;
    }
}

void BlendTwoPosesPerBone(Span<const Transform3f> first, Span<const Transform3f> second,
                          Span<const float> weightsOfSecond, Span<const uint16> bones,
                          Span<Transform3f> out) noexcept {
    ROCKS_ASSERT(first.Size() == out.Size() && second.Size() == out.Size() &&
                 weightsOfSecond.Size() == out.Size());
    for (const uint16 bone : bones) {
        const float weight = weightsOfSecond[bone];
        Transform3f value;
        if (animation_runtime_detail::IsFullWeight(weight)) {
            value = second[bone];
        } else if (animation_runtime_detail::IsRelevantWeight(weight)) {
            value = OverwriteWeighted(first[bone], 1.0f - weight);
            AccumulateShortestRotation(value, second[bone], weight);
        } else {
            value = first[bone];
        }

        value.rotation = animation_runtime_detail::NormalizeOrIdentity(value.rotation);
        out[bone] = value;
    }
}

void NormalizePoseRotations(Span<const uint16> bones, Span<Transform3f> pose) noexcept {
    for (const uint16 bone : bones) {
        pose[bone].rotation = animation_runtime_detail::NormalizeOrIdentity(pose[bone].rotation);
    }
}

} // namespace rocks
