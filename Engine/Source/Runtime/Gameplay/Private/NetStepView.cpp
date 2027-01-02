#include <Gameplay/NetStepView.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks {
namespace {

// 이보다 작게 남은 차이는 보이지 않는다.
constexpr double SettledDistance = 0.01;
constexpr double SettledRotationDot = 1.0 - 1.0e-9;
constexpr double FollowSeconds = 0.25;

} // namespace

NetViewPlace NetStepView::Between(double alpha) const noexcept {
    if (previous_ == current_) {
        return current_;
    }

    return {.location = previous_.location + (current_.location - previous_.location) * alpha,
            .rotation = Slerp(previous_.rotation, current_.rotation, alpha)};
}

void NetStepView::Correct(const NetViewPlace& now, bool hasRerun, bool hasTeleported, double speed,
                          const NetViewSettings& settings) noexcept {
    // 다시 돌리지 않았으면 앞 tick의 바른 자리를 모른다.
    if (hasTeleported || (!hasRerun && !(now == current_))) {
        previous_ = now;
    }

    current_ = now;
    if (!hasDrawn_) {
        return;
    }

    const NetViewPlace target = Between(alpha_);
    offset_ = {};
    const Vec3d distance = drawn_.location - target.location;
    if (distance.Length() <= math::Max(settings.teleportDistance, speed * FollowSeconds)) {
        offset_ = {.location = distance, .rotation = drawn_.rotation * target.rotation.Conjugate()};
    }
}

void NetStepView::Decay(double elapsedSeconds, const NetViewSettings& settings) noexcept {
    if (offset_ == NetViewPlace{}) {
        return;
    }

    const double halfLives = settings.halfLifeMs != 0 ? elapsedSeconds * 1000.0 /
                                                            static_cast<double>(settings.halfLifeMs)
                                                      : 1.0e3;
    const double left = platform::PlatformMath::Pow(0.5, halfLives);
    offset_.location = offset_.location * left;
    offset_.rotation = Slerp(Quatd::Identity(), offset_.rotation, left);
    if (offset_.location.Length() < SettledDistance &&
        math::Abs(offset_.rotation.w) > SettledRotationDot) {
        offset_ = {};
    }
}

NetViewPlace NetStepView::Show(const NetViewPlace& now, double alpha, double elapsedSeconds,
                               bool hasTeleported, const NetViewSettings& settings) noexcept {
    // 스텝 밖에서 옮긴 것은 이을 앞 자리가 없다.
    if (!hasDrawn_ || !(now == current_)) {
        previous_ = now;
        current_ = now;
    }

    if (hasTeleported) {
        offset_ = {};
    }

    Decay(elapsedSeconds, settings);
    alpha_ = alpha;
    drawn_ = Between(alpha);
    if (!(offset_ == NetViewPlace{})) {
        drawn_.location = drawn_.location + offset_.location;
        drawn_.rotation = offset_.rotation * drawn_.rotation;
    }

    hasDrawn_ = true;
    return drawn_;
}

void NetStepView::Place(const NetViewPlace& now) noexcept {
    previous_ = now;
    current_ = now;
    drawn_ = now;
    offset_ = {};
    hasDrawn_ = true;
}

} // namespace rocks
