#include "SkyCarrierTurrets.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 이보다 큰 포탑은 주포다.
constexpr float MainGunScale = 0.4f;

// 표적을 바꾸는 간격, 새 표적으로 도는 시간(초), 표적이 움직이는 빠르기(도/초)다.
struct Drill {
    double window;
    double slew;
    double drift;
};

constexpr Drill MainGuns{8.0, 2.6, 2.2};
constexpr Drill PointDefence{3.6, 0.75, 9.0};
// 포탑마다 반응이 늦는 시간의 최댓값(초)이다.
constexpr double MaxDelay = 0.9;

// 표적의 거리(cm)와 고각(도) 범위다.
constexpr double NearContact = 60000.0;
constexpr double FarContact = 160000.0;
constexpr double LowContact = 6.0;
constexpr double HighContact = 38.0;

// 포신의 고각 범위(도)다. 방위마다의 한도는 배치 표에 있다.
constexpr double MinElevation = -2.0;
constexpr double MaxElevation = 62.0;

// 가까이 온 기체를 겨누기 시작하는 거리와 온전히 겨누는 거리(cm)다.
constexpr double WatchDistance = 170000.0;
constexpr double LockDistance = 110000.0;
// 기체가 머리 위로 지나가면 방위가 순식간에 뒤집히므로 이 고각(도)부터 놓아준다.
constexpr double ReleaseElevation = 35.0;
constexpr double LostElevation = 62.0;
// 포탑 바로 곁(cm)을 스치는 기체도 따라잡을 수 없어 놓아준다.
constexpr double LostDistance = 10000.0;
constexpr double ReleaseDistance = 30000.0;

struct Angles {
    double yaw;
    double pitch;
    // 한도로 자르기 전의 고각과 표적까지의 거리(cm)다.
    double elevation;
    double distance;
};

// 표적 번호와 항목으로 정하는 0–1 값이다.
double Chance(rocks::uint32 group, rocks::int64 window, rocks::uint32 item) noexcept {
    rocks::uint32 value =
        group * 0x9e3779b9u ^ static_cast<rocks::uint32>(window) * 0x85ebca6bu ^ item * 0xc2b2ae35u;
    value = (value ^ (value >> 15)) * 0x2c1b3c6du;
    value = (value ^ (value >> 12)) * 0x297a2d39u;
    value ^= value >> 15;
    return static_cast<double>(value) / 4294967296.0;
}

double Between(double low, double high, double alpha) noexcept {
    return low + (high - low) * alpha;
}

// window번째 표적의 항모 기준 자리(cm)다. 매달린 포탑의 표적은 아래에 있다.
rocks::Vec3d ContactAt(const Drill& drill, bool hangs, rocks::int64 window,
                       double seconds) noexcept {
    const rocks::uint32 group = (hangs ? 1u : 0u) + (&drill == &MainGuns ? 0u : 2u);
    const double age = seconds - static_cast<double>(window) * drill.window;
    const double drift = drill.drift * (Chance(group, window, 3) < 0.5 ? -1.0 : 1.0);
    const double azimuth =
        rocks::math::DegreesToRadians(360.0 * Chance(group, window, 0) + drift * age);
    const double elevation =
        rocks::math::DegreesToRadians(Between(LowContact, HighContact, Chance(group, window, 1)));
    const double range = Between(NearContact, FarContact, Chance(group, window, 2));
    const double level = range * rocks::math::Cos(elevation);
    return rocks::Vec3d(level * rocks::math::Cos(azimuth), level * rocks::math::Sin(azimuth),
                        range * rocks::math::Sin(elevation) * (hangs ? -1.0 : 1.0));
}

double WrapDegrees(double degrees) noexcept {
    return degrees - 360.0 * rocks::math::Floor((degrees + 180.0) / 360.0);
}

// 회전 한도 안의 방위(도)다. 한도 너머에서는 닫힌 쪽의 한가운데에서 0이 되게 되돌아온다: 그냥
// 자르면 표적이 그쪽을 지날 때 한쪽 끝에서 반대쪽 끝으로 한 frame에 뒤집힌다.
double LimitTraverse(const SkyCarrierTurret& turret, double yaw) noexcept {
    const double from = turret.turnFrom;
    const double to = turret.turnTo;
    if (yaw >= from && yaw <= to) {
        return yaw;
    }

    const double half = (360.0 - (to - from)) * 0.5;
    const double pastTo = yaw > to ? yaw - to : yaw + 360.0 - to;
    return pastTo <= half ? to * (1.0 - pastTo / half) : from * (pastTo - half) / half;
}

// 포신이 배와 둘레의 물체에 닿지 않는 가장 낮은 고각(도)이다. yaw는 쉬는 방향에서 잰다.
double LowestElevation(const SkyCarrierTurret& turret, double yaw) noexcept {
    constexpr rocks::int32 Steps =
        static_cast<rocks::int32>(sizeof(turret.lowest) / sizeof(turret.lowest[0])) - 1;
    const double at = rocks::math::Clamp((yaw + 180.0) * Steps / 360.0, 0.0, double{Steps});
    const rocks::int32 index =
        rocks::math::Min(static_cast<rocks::int32>(rocks::math::Floor(at)), Steps - 1);
    return Between(turret.lowest[index], turret.lowest[index + 1], at - index);
}

// 포탑에서 본 표적의 각도다. yaw는 쉬는 방향에서 잰다.
Angles Toward(const SkyCarrierTurret& turret, const rocks::Vec3d& contact) noexcept {
    const double side = turret.hangs ? -1.0 : 1.0;
    const rocks::Vec3d local(contact.x - turret.x, (contact.y - turret.y) * side,
                             (contact.z - turret.z) * side);
    const double level = rocks::math::Sqrt(local.x * local.x + local.y * local.y);
    const double yaw = rocks::math::RadiansToDegrees(rocks::math::Atan2(local.y, local.x));
    const double pitch = rocks::math::RadiansToDegrees(rocks::math::Atan2(local.z, level));
    return Angles{LimitTraverse(turret, WrapDegrees(yaw - turret.yaw * side)),
                  rocks::math::Clamp(pitch, MinElevation, MaxElevation), pitch, local.Length()};
}

Angles Blend(const Angles& from, const Angles& to, double alpha) noexcept {
    return Angles{Between(from.yaw, to.yaw, alpha), Between(from.pitch, to.pitch, alpha),
                  Between(from.elevation, to.elevation, alpha),
                  Between(from.distance, to.distance, alpha)};
}

} // namespace

SkyCarrierAim SkyCarrierAimAt(rocks::uint32 index, double seconds,
                              const rocks::Vec3d* visitor) noexcept {
    const SkyCarrierTurret& turret = SkyCarrierTurrets[index];
    const Drill& drill = turret.scale > MainGunScale ? MainGuns : PointDefence;
    const double delayed = seconds - MaxDelay * Chance(7, index, 0);
    const auto window = static_cast<rocks::int64>(rocks::math::Floor(delayed / drill.window));
    const double age = delayed - static_cast<double>(window) * drill.window;
    Angles aim = Blend(Toward(turret, ContactAt(drill, turret.hangs, window - 1, delayed)),
                       Toward(turret, ContactAt(drill, turret.hangs, window, delayed)),
                       rocks::math::SmoothStep(0.0, drill.slew, age));
    if (visitor != nullptr) {
        const Angles sight = Toward(turret, *visitor);
        const double near =
            1.0 - rocks::math::SmoothStep(LockDistance, WatchDistance, visitor->Length());
        const double held =
            (1.0 - rocks::math::SmoothStep(ReleaseElevation, LostElevation, sight.elevation)) *
            rocks::math::SmoothStep(LostDistance, ReleaseDistance, sight.distance);
        aim = Blend(aim, sight, near * held);
    }

    aim.pitch = rocks::math::Max(aim.pitch, LowestElevation(turret, aim.yaw));
    const double side = turret.hangs ? -1.0 : 1.0;
    const rocks::Quatd mount =
        rocks::Rotator<double>(0.0, 0.0, turret.hangs ? 180.0 : 0.0).ToQuaternion();
    SkyCarrierAim result;
    result.house =
        mount * rocks::Rotator<double>(0.0, turret.yaw * side + aim.yaw, 0.0).ToQuaternion();
    result.guns = rocks::Rotator<double>(aim.pitch, 0.0, 0.0).ToQuaternion();
    return result;
}

} // namespace sandbox
