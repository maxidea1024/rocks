#include "SkyCarrierSortie.h"

#include "SkyCarrierLayout.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

constexpr double KnotSeconds = 2.0;
constexpr double Centimeters = 100.0;
constexpr double Gravity = 980.0;
constexpr double MaxBankDegrees = 62.0;

// 조절점이다(m). 배열의 i번이 (i - 1) × KnotSeconds 시각의 자리를 끌어당긴다.
struct Knot {
    double x;
    double y;
    double z;
};

// 이함: 항모 원점 기준의 강습기 자리다.
constexpr Knot LaunchPath[] = {
    {-20.0, 0.0, 3.5},       {-20.0, 0.0, 4.0},      {-18.0, 0.0, 8.0},
    {-8.0, 0.0, 12.0},       {22.0, 0.0, 13.0},      {84.0, 0.0, 11.0},
    {186.0, 4.0, 3.0},       {330.0, 30.0, -32.0},   {510.0, 100.0, -130.0},
    {710.0, 230.0, -310.0},  {920.0, 420.0, -560.0}, {1140.0, 660.0, -860.0},
    {1370.0, 940.0, -1180.0}};

// 이함을 보는 카메라의 강습기에 대한 자리다. 갑판 앞쪽에서 기다리다 머리 위로 보내고 뒤를 따른다.
constexpr Knot LaunchCamera[] = {{44.0, 4.0, -1.0},    {44.0, 4.0, -1.5},    {43.0, 5.0, -4.5},
                                 {37.0, 12.0, -7.0},   {13.0, 18.0, -5.0},   {-15.0, 17.0, 1.0},
                                 {-33.0, 8.0, 8.0},    {-38.0, -2.0, 11.0},  {-36.0, -12.0, 15.0},
                                 {-30.0, -20.0, 20.0}, {-26.0, -24.0, 22.0}, {-24.0, -26.0, 23.0},
                                 {-24.0, -26.0, 23.0}};

// 복귀: x는 갑판 위를 지나는 자리까지 남은 거리(항로 방향), y는 항로의 오른쪽, z는 높이다.
// 구름 윗면은 배 근처에서 -850쯤이고 멀리서는 -1370에서 -750 사이다.
constexpr Knot ReturnPath[] = {
    {-3360.0, 0.0, -1280.0},  {-3040.0, 0.0, -1240.0},  {-2720.0, -18.0, -1130.0},
    {-2400.0, -42.0, -950.0}, {-2080.0, -36.0, -780.0}, {-1760.0, 24.0, -725.0},
    {-1440.0, 72.0, -735.0},  {-1120.0, 48.0, -650.0},  {-800.0, -12.0, -455.0},
    {-480.0, -30.0, -215.0},  {-160.0, -6.0, 2.0},      {160.0, 0.0, 50.0},
    {480.0, 0.0, 85.0},       {800.0, 0.0, 125.0},      {1120.0, 0.0, 170.0}};
// 항로가 지나는 갑판 위의 점(m)과 방향이다. 해가 왼쪽 앞에 오도록 좌현 함수 쪽에서 들어온다.
constexpr Knot ReturnOver{40.0, 0.0, 0.0};
constexpr double ReturnYawDegrees = 140.0;

// 앞서 나는 전투기다: 앞선 시간(초)과 강습기 항로에서 벗어난 오른쪽·위쪽 거리(cm)다.
struct Escort {
    double lead;
    double right;
    double up;
};

constexpr Escort Escorts[] = {{0.42, 2300.0, 500.0}, {0.66, -2700.0, 900.0}};

constexpr double LaunchFieldOfView = 62.0;
constexpr double CockpitFieldOfView = 90.0;
// 조종사는 계기판이 보일 만큼 고개를 숙이고, 항모가 있는 쪽으로 이 비율과 한도(도)만큼 돌아본다.
// 갑판에 닿기 직전(초 구간)에는 다시 정면을 본다.
constexpr double CockpitPitchDegrees = -10.0;
constexpr double GazeShare = 0.7;
constexpr double MaxGazeYawDegrees = 12.0;
constexpr double MaxGazePitchDegrees = 8.0;
constexpr double GazeReturnStart = 16.0;
constexpr double GazeReturnEnd = 18.4;
// 구름 속에서 기체가 떨리는 크기(도)와, 떨림이 사라지는 높이 구간(cm)이다.
constexpr double ShakeDegrees = 0.35;
constexpr double ShakeFullZ = -90000.0;
constexpr double ShakeGoneZ = -74000.0;

struct Sample {
    rocks::Vec3d location;
    rocks::Vec3d velocity;
    rocks::Vec3d acceleration;
};

template <rocks::usize Count>
Sample Along(const Knot (&knots)[Count], double seconds) noexcept {
    const double scaled =
        rocks::math::Clamp(seconds / KnotSeconds, 0.0, static_cast<double>(Count - 3));
    const rocks::usize index =
        rocks::math::Min(static_cast<rocks::usize>(scaled), Count - rocks::usize{4});
    const double u = scaled - static_cast<double>(index);
    const double v = 1.0 - u;
    const double weight[4] = {v * v * v / 6.0, (3.0 * u * u * u - 6.0 * u * u + 4.0) / 6.0,
                              (3.0 * v * v * v - 6.0 * v * v + 4.0) / 6.0, u * u * u / 6.0};
    const double rate[4] = {-0.5 * v * v, 1.5 * u * u - 2.0 * u, 2.0 * v - 1.5 * v * v,
                            0.5 * u * u};
    const double bend[4] = {v, 3.0 * u - 2.0, 3.0 * v - 2.0, u};
    Sample sample;
    for (rocks::usize i = 0; i < 4; ++i) {
        const Knot& knot = knots[index + i];
        const rocks::Vec3d at = rocks::Vec3d(knot.x, knot.y, knot.z) * Centimeters;
        sample.location = sample.location + at * weight[i];
        sample.velocity = sample.velocity + at * (rate[i] / KnotSeconds);
        sample.acceleration = sample.acceleration + at * (bend[i] / (KnotSeconds * KnotSeconds));
    }

    return sample;
}

// 항로 좌표(앞, 오른쪽, 위)를 항모 좌표로 돌린다.
rocks::Vec3d FromRoute(const rocks::Vec3d& value) noexcept {
    const double yaw = rocks::math::DegreesToRadians(ReturnYawDegrees);
    const double c = rocks::math::Cos(yaw);
    const double s = rocks::math::Sin(yaw);
    return rocks::Vec3d(value.x * c - value.y * s, value.x * s + value.y * c, value.z);
}

Sample ReturnAt(double seconds) noexcept {
    const Sample route = Along(ReturnPath, seconds);
    return Sample{FromRoute(route.location) +
                      rocks::Vec3d(ReturnOver.x, ReturnOver.y, ReturnOver.z) * Centimeters,
                  FromRoute(route.velocity), FromRoute(route.acceleration)};
}

// 기수는 속도 방향이고 옆 가속만큼 안쪽으로 기운다. 떠 있는 동안(느릴 때)은 기수가 함수를 본다.
rocks::Rotator<double> Facing(const Sample& sample) noexcept {
    constexpr double Slow = 6000.0;
    const double hover = rocks::math::Max(0.0, 1.0 - sample.velocity.Length() / Slow);
    rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(
        sample.velocity + rocks::Vec3d(4000.0 * hover, 0.0, 0.0));
    const double yaw = rocks::math::DegreesToRadians(rotation.yaw);
    const double lateral = sample.acceleration.y * rocks::math::Cos(yaw) -
                           sample.acceleration.x * rocks::math::Sin(yaw);
    rotation.roll =
        rocks::math::Clamp(rocks::math::RadiansToDegrees(rocks::math::Atan2(lateral, Gravity)),
                           -MaxBankDegrees, MaxBankDegrees);
    return rotation;
}

void Shake(double seconds, double z, rocks::Rotator<double>& rotation) noexcept {
    const double amount =
        ShakeDegrees * rocks::math::Clamp((ShakeGoneZ - z) / (ShakeGoneZ - ShakeFullZ), 0.0, 1.0);
    rotation.pitch += amount * (0.6 * rocks::math::Sin(seconds * 23.0) +
                                0.4 * rocks::math::Sin(seconds * 37.0 + 1.0));
    rotation.roll += amount * (0.9 * rocks::math::Sin(seconds * 17.0 + 2.0) +
                               0.5 * rocks::math::Sin(seconds * 31.0));
}

// 기체 좌표에서 본 항모 쪽으로 고개를 돌린 각도다.
rocks::Rotator<double> Gaze(const rocks::Vec3d& toShip, double seconds) noexcept {
    const double back =
        rocks::math::Clamp((GazeReturnEnd - seconds) / (GazeReturnEnd - GazeReturnStart), 0.0, 1.0);
    const double share = GazeShare * back * back * (3.0 - 2.0 * back);
    const rocks::Rotator<double> toward = rocks::Rotator<double>::FromDirection(toShip);
    return rocks::Rotator<double>(
        CockpitPitchDegrees +
            share * rocks::math::Clamp(toward.pitch, -MaxGazePitchDegrees, MaxGazePitchDegrees),
        share * rocks::math::Clamp(toward.yaw, -MaxGazeYawDegrees, MaxGazeYawDegrees), 0.0);
}

} // namespace

bool SkyCarrierSortieAt(const rocks::Vec3d& origin, rocks::uint32 index, SkyCarrierSortieLeg leg,
                        double seconds, SkyCarrierPose& pose) noexcept {
    const double length =
        leg == SkyCarrierSortieLeg::Launch ? SkyCarrierLaunchSeconds : SkyCarrierReturnSeconds;
    if (index >= SkyCarrierSortieAircraft || seconds < 0.0 || seconds > length) {
        return false;
    }

    if (index == 0) {
        const Sample sample =
            leg == SkyCarrierSortieLeg::Launch ? Along(LaunchPath, seconds) : ReturnAt(seconds);
        rocks::Rotator<double> rotation = Facing(sample);
        if (leg == SkyCarrierSortieLeg::Return) {
            Shake(seconds, sample.location.z, rotation);
        }

        pose.location = origin + sample.location;
        pose.rotation = rotation.ToQuaternion();
        return true;
    }

    if (leg == SkyCarrierSortieLeg::Launch) {
        return false;
    }

    const Escort& escort = Escorts[index - 1];
    const Sample sample = ReturnAt(seconds + escort.lead);
    const rocks::Rotator<double> rotation = Facing(sample);
    const double yaw = rocks::math::DegreesToRadians(rotation.yaw);
    pose.location = origin + sample.location +
                    rocks::Vec3d(-rocks::math::Sin(yaw) * escort.right,
                                 rocks::math::Cos(yaw) * escort.right, escort.up);
    pose.rotation = rotation.ToQuaternion();
    return true;
}

ShowcaseTourPose SkyCarrierSortieCameraAt(const rocks::Vec3d& origin, SkyCarrierSortieLeg leg,
                                          double seconds) noexcept {
    ShowcaseTourPose camera;
    if (leg == SkyCarrierSortieLeg::Launch) {
        // 기체 원점은 바퀴 높이다. 동체 가운데를 본다.
        const rocks::Vec3d body =
            Along(LaunchPath, seconds).location + rocks::Vec3d(0.0, 0.0, 320.0);
        const rocks::Vec3d offset = Along(LaunchCamera, seconds).location;
        camera.location = origin + body + offset;
        camera.rotation = rocks::Rotator<double>::FromDirection(offset * -1.0);
        camera.fieldOfView = LaunchFieldOfView;
        return camera;
    }

    SkyCarrierPose pose;
    (void)SkyCarrierSortieAt(origin, 0, leg,
                             rocks::math::Clamp(seconds, 0.0, SkyCarrierReturnSeconds), pose);
    const rocks::Vec3d eye(SkyCarrierLifterEye.x, SkyCarrierLifterEye.y, SkyCarrierLifterEye.z);
    camera.location = pose.location + pose.rotation.RotateVector(eye);
    // 단위 회전의 곱이라 실패하지 않는다.
    const auto rotation = rocks::Rotator<double>::TryFromQuaternion(
        pose.rotation *
        Gaze(pose.rotation.UnrotateVector(origin - camera.location), seconds).ToQuaternion());
    if (rotation) {
        camera.rotation = rotation.Value();
    }

    camera.fieldOfView = CockpitFieldOfView;
    return camera;
}

} // namespace sandbox
