#pragma once

#include <Core/Math/Quaternion.h>

// AnimationRuntime 내부 pose 수학 도우미다(Docs/Design/AnimationRuntime 7.1절).
namespace rocks::animation_runtime_detail {

// 회전 정규화의 길이 제곱 하한이다(UE VectorNormalizeSafe — SmallLengthThreshold).
inline constexpr float NormalizeSmallLengthSquared = 1.0e-8f;

// 의미 있는 가중치의 하한이다(UE ZERO_ANIMWEIGHT_THRESH — FAnimWeight).
inline constexpr float ZeroAnimWeightThreshold = 1.0e-5f;

// OrientAndScale 애니메이션 이동이 원본 기준 이동과 같다고 보는 허용 오차다(UE
// BONE_TRANS_RT_ORIENT_AND_SCALE_PRECISION). 연결(double)과 평가(float)가 함께 쓴다.
inline constexpr double OrientAndScalePrecision = 0.001;

// scale 역수 하한이다(UE GetSafeScaleReciprocal 기본 UE_SMALL_NUMBER).
inline constexpr double ScaleReciprocalSmallNumber = 1.0e-8;

// UE GetSafeScaleReciprocal 성분 하나: |value| ≤ 1e-8이면 0이다.
template <typename T>
T SafeScaleReciprocal(T value) noexcept {
    return math::Abs(value) <= static_cast<T>(ScaleReciprocalSmallNumber) ? T(0) : T(1) / value;
}

// UE NormalizeRotation(VectorNormalizeQuaternion): 길이 제곱이 하한 미만이면 항등이다.
inline Quat NormalizeOrIdentity(const Quat& value) noexcept {
    const float lengthSquared = value.LengthSquared();
    if (!(lengthSquared >= NormalizeSmallLengthSquared)) {
        return Quat::Identity();
    }

    const float inverse = 1.0f / math::Sqrt(lengthSquared);
    return Quat(value.x * inverse, value.y * inverse, value.z * inverse, value.w * inverse);
}

// UE FAnimWeight::IsRelevant.
inline bool IsRelevantWeight(float weight) noexcept {
    return weight > ZeroAnimWeightThreshold;
}

// UE FAnimWeight::IsFullWeight.
inline bool IsFullWeight(float weight) noexcept {
    return weight >= 1.0f - ZeroAnimWeightThreshold;
}

} // namespace rocks::animation_runtime_detail
