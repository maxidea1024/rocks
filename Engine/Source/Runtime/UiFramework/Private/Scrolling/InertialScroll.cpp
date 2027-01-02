#include <UiFramework/Scrolling/InertialScroll.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// UE FInertialScrollManager와 그 콘솔 변수의 기본값이다.
constexpr double SampleSeconds = 0.1;
constexpr float GlideFriction = 2;
constexpr float GlideDrag = 100;

} // namespace

InertialScroll::InertialScroll(Allocator& allocator) noexcept : samples_(allocator) {
}

void InertialScroll::AddSample(float distance, double seconds) noexcept {
    if (!math::IsFinite(distance) || !math::IsFinite(seconds) || seconds < 0) {
        return;
    }

    clock_ += seconds;
    usize expired = 0;
    while (expired < samples_.Size() && clock_ - samples_[expired].time > SampleSeconds) {
        ++expired;
    }

    for (usize i = expired; i > 0; --i) {
        (void)samples_.TryRemoveAt(i - 1);
    }

    velocity_ = 0;
    // 표본을 담지 못하면 미끄러지지 않을 뿐이다.
    if (!samples_.TryPushBack({distance, clock_})) {
        return;
    }

    float total = 0;
    for (const Sample& sample : samples_) {
        total += sample.distance;
    }

    const double duration = clock_ - samples_[0].time;
    if (duration > 0) {
        velocity_ = static_cast<float>(total / duration);
    }
}

float InertialScroll::Advance(double seconds) noexcept {
    samples_.Clear();
    if (velocity_ == 0 || !math::IsFinite(seconds) || seconds <= 0) {
        return 0;
    }

    const float elapsed = static_cast<float>(seconds);
    const float speed = math::Abs(velocity_);
    const float left = math::Max(0.0f, speed - (GlideFriction * speed + GlideDrag) * elapsed);
    velocity_ = velocity_ > 0 ? left : -left;
    return velocity_ * elapsed;
}

bool InertialScroll::IsMoving() const noexcept {
    return velocity_ != 0;
}

void InertialScroll::Stop() noexcept {
    samples_.Clear();
    velocity_ = 0;
}

} // namespace rocks::ui
