#include "SkyCarrierSortie.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierGlide.h"
#include "SkyCarrierGlidePath.h"
#include "SkyCarrierLayout.h"
#include "SkyCarrierSpline.h"
#include "SkyCarrierTunnel.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

constexpr double MaxBankDegrees = 62.0;

// 이함: 항모 원점 기준의 강습기 자리다. 바퀴는 하중으로 1.5 cm 눌려 갑판에 닿아 있다. 옆에 선
// 강습기와 날개 끝이 3 m 가까이 떨어지는 자리다.
constexpr SkyCarrierKnot LaunchPath[] = {
    {-20.0, 0.0, -0.015},  {-20.0, 0.0, -0.015},  {-20.0, 0.0, -0.015}, {-20.0, 0.0, -0.015},
    {-20.0, 0.0, -0.015},  {-20.0, 0.0, -0.015},  {-20.0, 0.0, 1.3},    {-18.0, 0.0, 6.0},
    {-8.0, 0.0, 11.0},     {22.0, 0.0, 13.0},     {84.0, 0.0, 11.0},    {188.0, 1.8, 9.2},
    {335.7, 9.6, 14.4},    {517.9, 31.9, 27.2},   {724.9, 75.9, 38.3},  {949.4, 148.9, 34.2},
    {1182.3, 252.6, 11.8}, {1417.9, 383.2, -26.0}};

// 이함의 기울기는 이 시간(초) 앞뒤의 가속을 가운데가 무겁게 섞고 중력을 이 배로 셈해 정한다: 무거운
// 기체가 굽이보다 먼저 천천히 눕고 30도를 넘지 않는다.
constexpr double LaunchBankSpread = 1.4;
constexpr double LaunchBankWeight = 1.6;

// 이함을 보는 카메라의 강습기에 대한 자리다. 열린 뒷문 뒤에서 시작해 펴지는 날개 끝을 돌아 앞으로
// 가고, 접히는 바퀴를 낮은 옆에서 올려다본 뒤 지나보내고 뒤를 따른다.
constexpr SkyCarrierKnot LaunchCamera[] = {
    {-15.5, 5.5, -1.2},   {-15.0, 6.0, -1.0},   {-14.0, 8.0, 0.5},    {-9.0, 12.0, 5.0},
    {3.0, 14.0, 6.5},     {14.0, 11.0, 3.0},    {20.0, 4.0, -1.5},    {20.0, 4.0, -4.5},
    {13.0, 8.0, -6.5},    {-4.0, 14.0, -4.0},   {-20.0, 13.0, 2.0},   {-31.0, 6.0, 8.0},
    {-36.0, -3.0, 12.0},  {-35.0, -12.0, 16.0}, {-30.0, -20.0, 20.0}, {-26.0, -24.0, 22.0},
    {-24.0, -26.0, 23.0}, {-24.0, -26.0, 23.0}};

// 복귀: x는 갑판 위를 지나는 자리까지 남은 거리(항로 방향), y는 항로의 오른쪽, z는 높이다.
// 구름 윗면은 배 근처에서 -850쯤이고 멀리서는 -1370에서 -750 사이다.
constexpr SkyCarrierKnot ReturnPath[] = {
    {-3360.0, 0.0, -1280.0},  {-3040.0, 0.0, -1240.0},  {-2720.0, -18.0, -1130.0},
    {-2400.0, -42.0, -950.0}, {-2080.0, -36.0, -780.0}, {-1760.0, 24.0, -725.0},
    {-1440.0, 72.0, -735.0},  {-1120.0, 48.0, -650.0},  {-800.0, -12.0, -455.0},
    {-480.0, -30.0, -215.0},  {-160.0, -6.0, 2.0},      {160.0, 0.0, 50.0},
    {480.0, 0.0, 85.0},       {800.0, 0.0, 125.0},      {1120.0, 0.0, 170.0}};
// 항로가 지나는 갑판 위의 점(m)과 방향이다. 해가 왼쪽 앞에 오도록 좌현 함수 쪽에서 들어온다.
constexpr SkyCarrierKnot ReturnOver{40.0, 0.0, 0.0};
constexpr double ReturnYawDegrees = 140.0;

// 앞서 나는 전투기다: 앞선 시간(초)과 강습기 항로에서 벗어난 오른쪽·위쪽 거리(cm)다.
struct Escort {
    double lead;
    double right;
    double up;
};

constexpr Escort Escorts[] = {{0.42, 2300.0, 500.0}, {0.66, -2700.0, 900.0}};

constexpr double LaunchFieldOfView = 62.0;
constexpr double CockpitFieldOfView = 96.0;
// 눈보다 뒤로 빼고 조금 올린 카메라의 자리(기체 기준 cm)다. 계기판이 화면에 들어오게 한다. 카메라는
// 조종사의 헬멧(반지름 14.8 cm) 안에 있어야 한다: 밖으로 나가면 헬멧이 앞을 가린다.
constexpr rocks::Vec3d CockpitEyeOffset(-13.0, 0.0, 3.0);
// 조종사는 계기판이 보일 만큼 고개를 숙이고, 항모가 있는 쪽으로 이 비율과 한도(도)만큼 돌아본다.
// 갑판에 닿기 직전(초 구간)에는 다시 정면을 본다.
constexpr double CockpitPitchDegrees = -14.0;
constexpr double GazeShare = 0.7;
constexpr double MaxGazeYawDegrees = 12.0;
constexpr double MaxGazePitchDegrees = 8.0;
constexpr double GazeReturnStart = 16.0;
constexpr double GazeReturnEnd = 18.4;
// 구름 속에서 기체가 떨리는 크기(도)와, 떨림이 사라지는 높이 구간(cm)이다.
constexpr double ShakeDegrees = 0.35;
constexpr double ShakeFullZ = -90000.0;
constexpr double ShakeGoneZ = -74000.0;

// 항로 좌표(앞, 오른쪽, 위)를 항모 좌표로 돌린다.
rocks::Vec3d FromRoute(const rocks::Vec3d& value) noexcept {
    const double yaw = rocks::math::DegreesToRadians(ReturnYawDegrees);
    const double c = rocks::math::Cos(yaw);
    const double s = rocks::math::Sin(yaw);
    return rocks::Vec3d(value.x * c - value.y * s, value.x * s + value.y * c, value.z);
}

SkyCarrierSample ReturnAt(double seconds) noexcept {
    const SkyCarrierSample route = SkyCarrierAlong(ReturnPath, seconds);
    return SkyCarrierSample{FromRoute(route.location) +
                                rocks::Vec3d(ReturnOver.x, ReturnOver.y, ReturnOver.z) *
                                    SkyCarrierCentimeters,
                            FromRoute(route.velocity), FromRoute(route.acceleration)};
}

// 기수는 속도 방향이고 느끼는 무게(load — 가속과 중력을 버티는 힘)의 옆 성분만큼 안쪽으로 기운다.
// 떠 있는 동안(느릴 때)은 기수가 함수를 본다.
rocks::Rotator<double> Facing(const SkyCarrierSample& sample, const rocks::Vec3d& load) noexcept {
    constexpr double Slow = 6000.0;
    const double hover = rocks::math::Max(0.0, 1.0 - sample.velocity.Length() / Slow);
    rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(
        sample.velocity + rocks::Vec3d(4000.0 * hover, 0.0, 0.0));
    const double yaw = rocks::math::DegreesToRadians(rotation.yaw);
    const double lateral = load.y * rocks::math::Cos(yaw) - load.x * rocks::math::Sin(yaw);
    rotation.roll =
        rocks::math::Clamp(rocks::math::RadiansToDegrees(rocks::math::Atan2(lateral, load.z)),
                           -MaxBankDegrees, MaxBankDegrees);
    return rotation;
}

rocks::Rotator<double> Facing(const SkyCarrierSample& sample) noexcept {
    return Facing(sample,
                  rocks::Vec3d(sample.acceleration.x, sample.acceleration.y, SkyCarrierGravity));
}

rocks::Rotator<double> LaunchFacing(double seconds) noexcept {
    rocks::Vec3d load;
    double total = 0.0;
    for (rocks::int32 step = -SkyCarrierBankSamples; step <= SkyCarrierBankSamples; ++step) {
        const double at = seconds + LaunchBankSpread * step / SkyCarrierBankSamples;
        const double weight = SkyCarrierBankWeight(step);
        load = load + SkyCarrierAlong(LaunchPath, at).acceleration * weight;
        total += weight;
    }

    load = load * (1.0 / total);
    load.z = LaunchBankWeight * SkyCarrierGravity;
    return Facing(SkyCarrierAlong(LaunchPath, seconds), load);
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
    if (leg == SkyCarrierSortieLeg::Course) {
        // 강습기는 이 구간에 없다.
        if (index == 0 || index > SkyCarrierCourseAircraft) {
            return false;
        }

        pose = SkyCarrierCoursePoseAt(origin, index - 1, seconds);
        return true;
    }

    if (leg == SkyCarrierSortieLeg::Tunnel) {
        if (index == 0 || index > SkyCarrierTunnelAircraft) {
            return false;
        }

        pose = SkyCarrierTunnelPoseAt(origin, index - 1, seconds);
        return true;
    }

    if (leg == SkyCarrierSortieLeg::Glide) {
        if (index != 0 || seconds < 0.0 || seconds > SkyCarrierGlideSeconds) {
            return false;
        }

        pose = SkyCarrierGlidePoseAt(seconds);
        return true;
    }

    const double length =
        leg == SkyCarrierSortieLeg::Launch ? SkyCarrierLaunchSeconds : SkyCarrierReturnSeconds;
    if (index >= SkyCarrierSortieAircraft || seconds < 0.0 || seconds > length) {
        return false;
    }

    if (index == 0) {
        const SkyCarrierSample sample = leg == SkyCarrierSortieLeg::Launch
                                            ? SkyCarrierAlong(LaunchPath, seconds)
                                            : ReturnAt(seconds);
        rocks::Rotator<double> rotation =
            leg == SkyCarrierSortieLeg::Launch ? LaunchFacing(seconds) : Facing(sample);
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
    const SkyCarrierSample sample = ReturnAt(seconds + escort.lead);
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
    if (leg == SkyCarrierSortieLeg::Course) {
        return SkyCarrierCourseCameraAt(origin, seconds);
    }

    if (leg == SkyCarrierSortieLeg::Tunnel) {
        return SkyCarrierTunnelCameraAt(origin, seconds);
    }

    if (leg == SkyCarrierSortieLeg::Glide) {
        return SkyCarrierGlideCameraAt(seconds);
    }

    ShowcaseTourPose camera;
    if (leg == SkyCarrierSortieLeg::Launch) {
        // 기체 원점은 바퀴 높이다. 동체 가운데를 본다.
        const rocks::Vec3d body =
            SkyCarrierAlong(LaunchPath, seconds).location + rocks::Vec3d(0.0, 0.0, 320.0);
        const rocks::Vec3d offset = SkyCarrierAlong(LaunchCamera, seconds).location;
        camera.location = origin + body + offset;
        camera.rotation = rocks::Rotator<double>::FromDirection(offset * -1.0);
        camera.fieldOfView = LaunchFieldOfView;
        return camera;
    }

    SkyCarrierPose pose;
    (void)SkyCarrierSortieAt(origin, 0, leg,
                             rocks::math::Clamp(seconds, 0.0, SkyCarrierReturnSeconds), pose);
    const rocks::Vec3d eye(SkyCarrierLifterEye.x, SkyCarrierLifterEye.y, SkyCarrierLifterEye.z);
    camera.location = pose.location + pose.rotation.RotateVector(eye + CockpitEyeOffset);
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
