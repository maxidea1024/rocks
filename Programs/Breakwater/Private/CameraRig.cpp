#include "CameraRig.h"

#include <math.h>

namespace breakwater {

void CameraRig::Advance(double deltaSeconds) noexcept {
    if (!playing_ || !(deltaSeconds > 0)) {
        return;
    }

    seconds_ += deltaSeconds;
    if (seconds_ >= Duration) {
        seconds_ = Duration;
        playing_ = false;
    }

    view_ = CameraAt(seconds_);
}

void CameraRig::Seek(double seconds, bool play) noexcept {
    seconds_ = seconds > 0 ? fmin(seconds, Duration) : 0;
    view_ = CameraAt(seconds_);
    playing_ = play && seconds_ < Duration;
    cut_ = true;
}

void CameraRig::Fly(double yawDegrees, double pitchDegrees, double forwardCm, double rightCm,
                    double upCm) noexcept {
    if (playing_) {
        return;
    }

    constexpr double PitchLimit = 89.0;
    constexpr double RadiansPerDegree = 0.017453292519943295;
    if (yawDegrees != 0) {
        view_.yaw = remainder(view_.yaw + yawDegrees, 360.0);
    }

    view_.pitch = fmax(-PitchLimit, fmin(PitchLimit, view_.pitch + pitchDegrees));

    // 앞뒤는 시선 방향, 좌우는 수평, 승강은 월드 Z다.
    const double yaw = view_.yaw * RadiansPerDegree;
    const double pitch = view_.pitch * RadiansPerDegree;
    const double horizontal = forwardCm * cos(pitch);
    view_.forward += horizontal * cos(yaw) - rightCm * sin(yaw);
    view_.right += horizontal * sin(yaw) + rightCm * cos(yaw);
    view_.height += forwardCm * sin(pitch) + upCm;
}

} // namespace breakwater
