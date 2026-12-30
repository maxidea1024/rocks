#include "../PoseMath.h"
#include "AnimationAttributeMath.h"
#include <AnimationRuntime/Attributes/AnimationAttributeAccumulator.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 변환의 수에서 회전과 크기의 자리다.
constexpr usize TransformRotationPlace = 3;
constexpr usize TransformScalePlace = 7;

// 가중의 합이 1과 이만큼 안에서 다르면 정수는 1로 본다. float 가중의 오차로 큰 정수가 달라지지
// 않게 한다.
constexpr double UnitTotalTolerance = 1.0e-5;

void AddVector(double* sums, const Vec3& value, double weight) noexcept {
    sums[0] += static_cast<double>(value.x) * weight;
    sums[1] += static_cast<double>(value.y) * weight;
    sums[2] += static_cast<double>(value.z) * weight;
}

// 지금까지의 합과 가까운 쪽의 부호로 더한다.
void AddShortestRotation(double* sums, const Quat& value, double weight) noexcept {
    const double x = static_cast<double>(value.x);
    const double y = static_cast<double>(value.y);
    const double z = static_cast<double>(value.z);
    const double w = static_cast<double>(value.w);
    const double dot = sums[0] * x + sums[1] * y + sums[2] * z + sums[3] * w;
    const double signedWeight = dot >= 0.0 ? weight : -weight;
    sums[0] += x * signedWeight;
    sums[1] += y * signedWeight;
    sums[2] += z * signedWeight;
    sums[3] += w * signedWeight;
}

Vec3 ToVector(const double* sums) noexcept {
    return Vec3(static_cast<float>(sums[0]), static_cast<float>(sums[1]),
                static_cast<float>(sums[2]));
}

// 단위 회전을 missing만큼 더해 정규화한다.
Quat ToRotation(const double* sums, double missing) noexcept {
    double total[4] = {sums[0], sums[1], sums[2], sums[3]};
    AddShortestRotation(total, Quat::Identity(), missing);
    // 가중의 합이 작을 수 있으므로 float으로 줄이기 전에 길이를 맞춘다.
    const double length = math::Sqrt(total[0] * total[0] + total[1] * total[1] +
                                     total[2] * total[2] + total[3] * total[3]);
    if (!(length > 0.0)) {
        return Quat::Identity();
    }

    return Quat(static_cast<float>(total[0] / length), static_cast<float>(total[1] / length),
                static_cast<float>(total[2] / length), static_cast<float>(total[3] / length));
}

} // namespace

void AnimationAttributeAccumulator::Add(const AnimationAttributeValue& value,
                                        AnimationAttributeBlendMode mode, double weight) noexcept {
    if (!(weight > static_cast<double>(animation_runtime_detail::ZeroAnimWeightThreshold))) {
        return;
    }

    ROCKS_ASSERT(count_ == 0 || top_.Index() == value.Index());
    if (count_ == 0) {
        mode_ = mode;
    }

    if (count_ == 0 || weight > topWeight_) {
        top_ = value;
        topWeight_ = weight;
    }

    ++count_;
    weight_ += weight;
    switch (AnimationAttributeTypeOf(value)) {
    case AnimationAttributeType::Float:
        sums_[0] += static_cast<double>(value.Get<float>()) * weight;
        break;
    case AnimationAttributeType::Int:
        sums_[0] += static_cast<double>(value.Get<int32>()) * weight;
        break;
    case AnimationAttributeType::Vector:
        AddVector(sums_, value.Get<Vec3>(), weight);
        break;
    case AnimationAttributeType::Quaternion:
        AddShortestRotation(sums_, value.Get<Quat>(), weight);
        break;
    case AnimationAttributeType::Transform: {
        const Transform3f& transform = value.Get<Transform3f>();
        AddVector(sums_, transform.translation, weight);
        AddShortestRotation(sums_ + TransformRotationPlace, transform.rotation, weight);
        AddVector(sums_ + TransformScalePlace, transform.scale, weight);
        break;
    }
    case AnimationAttributeType::Text:
        break;
    }
}

AnimationAttributeValue AnimationAttributeAccumulator::Finish(double total) const noexcept {
    ROCKS_ASSERT(count_ != 0);
    const double missing = total > weight_ ? total - weight_ : 0.0;
    const bool isOnly = count_ == 1 && weight_ == 1.0 && missing == 0.0;
    if (isOnly || mode_ == AnimationAttributeBlendMode::Override) {
        return top_;
    }

    switch (AnimationAttributeTypeOf(top_)) {
    case AnimationAttributeType::Float:
        return static_cast<float>(sums_[0]);
    case AnimationAttributeType::Int: {
        const double sum = weight_ + missing;
        const bool isUnit = math::Abs(sum - 1.0) <= UnitTotalTolerance;
        return animation_runtime_detail::RoundToAnimationAttributeInt(isUnit ? sums_[0] / sum
                                                                             : sums_[0]);
    }
    case AnimationAttributeType::Vector:
        return ToVector(sums_);
    case AnimationAttributeType::Quaternion:
        return ToRotation(sums_, missing);
    case AnimationAttributeType::Transform:
        return Transform3f(ToRotation(sums_ + TransformRotationPlace, missing), ToVector(sums_),
                           ToVector(sums_ + TransformScalePlace) +
                               Vec3::One() * static_cast<float>(missing));
    case AnimationAttributeType::Text:
        break;
    }

    return top_;
}

} // namespace rocks
