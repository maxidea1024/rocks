// 닿으면 휘는 식생의 스프링(Docs/Design/Foliage 14.3–14.5절).
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/Interactive/FoliageSpring.h>

namespace rocks {

namespace {

// 이보다 짧은 수평 벡터에는 방향이 없다(cm).
constexpr double SpringDirectionLength = 1.0e-4;
// 멈춘 것으로 보는 거리(cm)와 속도(cm/s)다.
constexpr double SpringRestThreshold = 1.0e-3;
// 이 값의 asin은 약 82도다. 1이면 식생이 땅에 묻힌다.
constexpr double SpringMaxBendSine = 0.99;

bool IsFiniteSpringVector(const Vec2d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y);
}

// 방향은 두고 길이만 limit까지로 줄인다.
Vec2d LimitSpringLength(const Vec2d& value, double limit) noexcept {
    const double length = value.Length();
    return length > limit ? value * (limit / length) : value;
}

} // namespace

Vec2d FoliageSpring::TouchDirection(const Vec2d& offset, const Vec2d& velocity) noexcept {
    return offset.NormalizedOr((-velocity).NormalizedOr(Vec2d::UnitX(), SpringDirectionLength),
                               SpringDirectionLength);
}

Vec2d FoliageSpring::TouchForce(const FoliageSpringSettings& settings, const Vec2d& direction,
                                double plantRadius, const Vec2d& offset,
                                double toucherRadius) noexcept {
    const double reach = offset.x * direction.x + offset.y * direction.y;
    const double depth = plantRadius + toucherRadius - reach;
    // NaN은 거짓이다.
    if (!(depth > 0.0)) {
        return Vec2d::Zero();
    }

    return direction * -math::Min(depth * settings.touchImpulseScale,
                                  static_cast<double>(settings.maxTouchImpulse));
}

Result<void> FoliageSpring::ApplyDamage(const FoliageSpringSettings& settings,
                                        const Vec2d& direction, double damage) noexcept {
    if (!IsFiniteSpringVector(direction) || !math::IsFinite(damage) || damage < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double force = math::Min(damage * settings.damageImpulseScale,
                                   static_cast<double>(settings.maxDamageImpulse));
    const Vec2d way = direction.NormalizedOr(Vec2d::Zero(), SpringDirectionLength);
    velocity_ = LimitSpringLength(velocity_ + way * (force * MaxStepSeconds), MaxSpeed);
    return Result<void>::Success();
}

void FoliageSpring::Advance(const FoliageSpringSettings& settings, const Vec2d& touchForce,
                            double seconds) noexcept {
    if (!IsFiniteSpringVector(touchForce) || !(seconds > 0.0)) {
        return;
    }

    const double total = math::Min(seconds, MaxAdvanceSeconds);
    const int32 steps = math::Max(static_cast<int32>(math::Ceil(total / MaxStepSeconds)), 1);
    const double step = total / steps;
    for (int32 at = 0; at < steps; ++at) {
        const Vec2d pull =
            position_ * (settings.stiffness + settings.stiffnessQuadratic * position_.Length()) +
            velocity_ * math::Min(static_cast<double>(settings.damping), 1.0 / step);
        const Vec2d force =
            LimitSpringLength(touchForce - pull, static_cast<double>(settings.maxForce));
        velocity_ = LimitSpringLength(velocity_ + force * step, MaxSpeed);
        position_ += velocity_ * step;
    }
}

bool FoliageSpring::IsResting() const noexcept {
    return position_.Length() < SpringRestThreshold && velocity_.Length() < SpringRestThreshold;
}

void FoliageSpring::Rest() noexcept {
    position_ = Vec2d::Zero();
    velocity_ = Vec2d::Zero();
}

Vec4 FoliageSpring::Bend() const noexcept {
    const double length = position_.Length();
    if (length < SpringDirectionLength) {
        return Vec4(0.0f, 0.0f, 1.0f, 0.0f);
    }

    // 점 × 위다.
    const double turns =
        math::Asin(math::Min(length / BendHeight, SpringMaxBendSine)) / (2.0 * math::Pi<double>);
    return Vec4(static_cast<float>(position_.y / length), static_cast<float>(-position_.x / length),
                0.0f, static_cast<float>(-turns));
}

} // namespace rocks
