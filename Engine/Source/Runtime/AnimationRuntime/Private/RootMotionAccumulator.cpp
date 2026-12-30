#include "PoseMath.h"
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Math/InterpCurveMath.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// MakeUpToFullWeight가 항등을 채우는 남은 가중 하한이다(UE UE_KINDA_SMALL_NUMBER).
constexpr float RootMotionFillWeightThreshold = 1.0e-4f;
// 정규화된 회전으로 보는 길이² 오차다(UE UE_THRESH_QUAT_NORMALIZED — IsRotationNormalized).
constexpr float RootMotionNormalizedSquaredTolerance = 0.01f;

Quat ScaleQuatComponents(const Quat& value, float scale) noexcept {
    return Quat(value.x * scale, value.y * scale, value.z * scale, value.w * scale);
}

bool IsRootMotionRotationNormalized(const Quat& value) noexcept {
    return math::Abs(1.0f - value.LengthSquared()) <= RootMotionNormalizedSquaredTolerance;
}

} // namespace

void RootMotionAccumulator::Accumulate(const Transform3f& piece) noexcept {
    if (!hasRootMotion_) {
        transform_ = piece;
        blendWeight_ = 1.0f;
        hasRootMotion_ = true;
    } else {
        transform_ = Transform3f::MultiplyDiscardShear(piece, transform_);
    }

    transform_.scale = Vec3::One();
}

void RootMotionAccumulator::Accumulate(const RootMotionAccumulator& other) noexcept {
    if (other.hasRootMotion_) {
        Accumulate(other.transform_);
    }
}

void RootMotionAccumulator::AccumulateWithBlend(const Transform3f& piece, float weight) noexcept {
    const Quat weighted = ScaleQuatComponents(piece.rotation, weight);
    if (hasRootMotion_) {
        // UE VectorAccumulateQuaternionShortestPath: 내적 ≥ 0이면 더하고 아니면 뺀다.
        const float sign = Dot(transform_.rotation, weighted) >= 0.0f ? 1.0f : -1.0f;
        const Quat& current = transform_.rotation;
        transform_.rotation = Quat(current.x + weighted.x * sign, current.y + weighted.y * sign,
                                   current.z + weighted.z * sign, current.w + weighted.w * sign);
        transform_.translation += piece.translation * weight;
        blendWeight_ += weight;
    } else {
        transform_.rotation = weighted;
        transform_.translation = piece.translation * weight;
        blendWeight_ = weight;
        hasRootMotion_ = true;
    }

    transform_.scale = Vec3::One();
}

void RootMotionAccumulator::AccumulateWithBlend(const RootMotionAccumulator& other,
                                                float weight) noexcept {
    if (other.hasRootMotion_) {
        AccumulateWithBlend(other.transform_, weight);
    }
}

void RootMotionAccumulator::MakeUpToFullWeight() noexcept {
    const float weightLeft = math::Max(1.0f - blendWeight_, 0.0f);
    if (weightLeft > RootMotionFillWeightThreshold) {
        AccumulateWithBlend(Transform3f::Identity(), weightLeft);
    }

    NormalizeRotation();
}

void RootMotionAccumulator::NormalizeRotation() noexcept {
    transform_.rotation = animation_runtime_detail::NormalizeOrIdentity(transform_.rotation);
}

RootMotionAccumulator RootMotionAccumulator::Consume(float alpha) noexcept {
    ROCKS_ASSERT(IsRootMotionRotationNormalized(transform_.rotation));
    Transform3f partial = Transform3f::Identity();
    partial.rotation = CurveSlerp(Quat::Identity(), transform_.rotation, alpha);
    partial.translation = transform_.translation * alpha;
    transform_ = transform_.RelativeToDiscardShear(partial);
    transform_.scale = Vec3::One();
    RootMotionAccumulator consumed;
    consumed.Accumulate(partial);
    return consumed;
}

void RootMotionAccumulator::ScaleTranslation(float scale) noexcept {
    transform_.translation *= scale;
}

void RootMotionAccumulator::Reset() noexcept {
    transform_ = Transform3f::Identity();
    blendWeight_ = 0.0f;
    hasRootMotion_ = false;
}

} // namespace rocks
