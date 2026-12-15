#include "CameraRig.h"

#include <math.h>

namespace breakwater {

namespace {

// Blender의 미터 좌표로 위치와 주시점을 따로 보간한다. 마지막 구간도 같은 접선을
// 공유하므로 북쪽 탑을 돌 때와 루프 경계에서 시선 속도가 연속이다.
struct FlightKey {
    double x, y, z;
    double lookX, lookY, lookZ;
    double fov;
};

constexpr FlightKey Flight[] = {
    {-14, -101, 16, 0, 7, 21, 66}, {-8, -91, 8, 0, 5, 17, 73},   {0, -74, 4.9, 3, -6, 15, 77},
    {6, -56, 4.3, 7, -19, 14, 83}, {11, -41, 10, 1, 0, 23, 84},  {24, -36, 18, 0, 4, 29, 86},
    {43, -32, 27, 0, 7, 28, 86},   {57, -11, 35, 1, 10, 31, 86}, {65, 14, 43, 0, 11, 34, 86},
    {54, 51, 51, 0, 10, 33, 85},   {19, 78, 57, 0, 9, 33, 85},   {-16, 81, 52, 0, 8, 33, 85},
    {-52, 60, 41, 0, 10, 33, 85},  {-66, 27, 34, 0, 11, 33, 84}, {-63, -10, 29, -1, 7, 32, 84},
    {-54, -43, 25, -3, 2, 30, 80}, {-39, -74, 26, 0, 0, 25, 75}, {-25, -97, 21, 0, 7, 23, 67},
};
constexpr int Count = sizeof(Flight) / sizeof(Flight[0]);
constexpr double Interval = 6;
constexpr double Period = Count * Interval;

Shot FlightAt(double time) noexcept {
    const int i = static_cast<int>(time / Interval);
    const double t = time / Interval - i;
    const auto curve = [=](double FlightKey::* field) noexcept {
        const double a = Flight[(i + Count - 1) % Count].*field;
        const double b = Flight[i % Count].*field;
        const double c = Flight[(i + 1) % Count].*field;
        const double d = Flight[(i + 2) % Count].*field;
        return b +
               0.5 * t * ((c - a) + t * ((2 * a - 5 * b + 4 * c - d) + t * (3 * (b - c) + d - a)));
    };
    const double x = curve(&FlightKey::x);
    const double y = curve(&FlightKey::y);
    const double z = curve(&FlightKey::z);
    const double dx = curve(&FlightKey::lookX) - x;
    const double dy = curve(&FlightKey::lookY) - y;
    constexpr double Degrees = 57.29577951308232;
    return {y * 100,
            x * 100,
            z * 100,
            Degrees * atan2(curve(&FlightKey::lookZ) - z, sqrt(dx * dx + dy * dy)),
            Degrees * atan2(dx, dy),
            curve(&FlightKey::fov)};
}

} // namespace

void CameraRig::Citadel(double seconds, bool play) noexcept {
    tracking_ = false;
    flybyRemaining_ = 0;
    seconds_ = fmod(fmax(0.0, seconds), Period);
    view_ = FlightAt(seconds_);
    playing_ = play;
    loop_ = true;
    cut_ = true;
}

void CameraRig::Advance(double deltaSeconds) noexcept {
    if (!playing_ || !(deltaSeconds > 0)) {
        return;
    }

    if (flybyRemaining_ > 0) {
        const double step = fmin(deltaSeconds, flybyRemaining_);
        constexpr double Speed = 2150.0;
        constexpr double RadiansPerDegree = 0.017453292519943295;
        const double yaw = view_.yaw * RadiansPerDegree;
        view_.forward -= Speed * step * sin(yaw);
        view_.right += Speed * step * cos(yaw);
        flybyRemaining_ -= step;
        playing_ = flybyRemaining_ > 0;
        return;
    }

    if (loop_) {
        seconds_ = fmod(seconds_ + deltaSeconds, Period);
        view_ = FlightAt(seconds_);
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
    loop_ = false;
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
