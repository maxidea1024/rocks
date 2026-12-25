#include "PoseMath.h"
#include <AnimationRuntime/PoseBlend.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

// UE BlendTransform<Overwrite>(Source * w): 성분마다 w를 곱한다(회전은 정규화하지 않는다).
Transform3f OverwriteWeighted(const Transform3f& source, float weight) noexcept {
    return Transform3f(Quat(source.rotation.x * weight, source.rotation.y * weight,
                            source.rotation.z * weight, source.rotation.w * weight),
                       source.translation * weight, source.scale * weight);
}

// UE AccumulateWithShortestRotation: 회전은 같은 반구로 맞춰 더한다.
void AccumulateShortestRotation(Transform3f& destination, const Transform3f& source,
                                float weight) noexcept {
    const Quat& rotation = source.rotation;
    Quat blended(rotation.x * weight, rotation.y * weight, rotation.z * weight,
                 rotation.w * weight);
    const Quat& current = destination.rotation;
    const float dot = current.x * blended.x + current.y * blended.y + current.z * blended.z +
                      current.w * blended.w;
    if (!(dot >= 0.0f)) {
        blended = Quat(-blended.x, -blended.y, -blended.z, -blended.w);
    }

    destination.rotation = Quat(current.x + blended.x, current.y + blended.y, current.z + blended.z,
                                current.w + blended.w);
    destination.translation = destination.translation + source.translation * weight;
    destination.scale = destination.scale + source.scale * weight;
}

} // namespace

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

} // namespace rocks
