#include "SkyCarrierMotion.h"

#include "SkyCarrierFlyby.h"
#include "SkyCarrierSortie.h"
#include "SkyCarrierTour.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrier{"Sandbox.SkyCarrier"};

constexpr double Tau = 6.283185307179586;
// 항모 흔들림이다: 주기가 서로 다른 두 진동이라 되풀이가 눈에 띄지 않는다. 10만 톤급이 떠 있는
// 느낌이라 1도보다 훨씬 작고 느리다.
constexpr double RollDegrees = 0.35;
constexpr double RollPeriod = 31.0;
constexpr double PitchDegrees = 0.18;
constexpr double PitchPeriod = 43.0;
constexpr double HeaveCentimeters = 60.0;
constexpr double HeavePeriod = 27.0;
// 부상 연출의 시작과 끝 높이(제자리 기준 cm)다. 배가 있는 자리의 구름 윗면은 -85000 ± 4000이다
// (M_CarrierClouds DeckAtShip + LayerBottom, 굴곡은 SwellAtShip). 가장자리가 옅어 150 m쯤
// 잠겨야 배가 가려진다. 꼬리날개가 약 9초, 갑판이 약 12초에 나온다. 평균 속도가 초속 10 m쯤이어야
// 200 m 선체가 무겁게 보인다.
constexpr double RiseFromCentimeters = -103000.0;
constexpr double RiseToCentimeters = -62000.0;
// 중력 가속도(cm/s²)와 기울임 한계(도)다.
constexpr double Gravity = 980.0;
constexpr double MaxBankDegrees = 62.0;

double Wave(double seconds, double period) noexcept {
    return rocks::math::Sin(seconds * Tau / period);
}

} // namespace

double SkyCarrierRiseAt(double seconds) noexcept {
    if (seconds >= SkyCarrierSettledSeconds) {
        return 0.0;
    }

    constexpr double Climb = RiseToCentimeters - RiseFromCentimeters;
    if (seconds < SkyCarrierRiseSeconds) {
        // 이미 떠오르는 채로 시작해 가운데서 가장 빠르고 끝까지 멈추지 않는다.
        const double t = rocks::math::Max(seconds, 0.0) / SkyCarrierRiseSeconds;
        return RiseFromCentimeters + Climb * t * (0.5 + t * (1.1 - 0.6 * t));
    }

    // 위 곡선의 끝 속도(0.9 × Climb ÷ 길이)를 이어받아 제자리에서 멈추는 3차 곡선(Hermite)이다.
    constexpr double Rest = SkyCarrierSettledSeconds - SkyCarrierRiseSeconds;
    constexpr double Tangent = 0.9 * Climb / SkyCarrierRiseSeconds * Rest;
    const double u = (seconds - SkyCarrierRiseSeconds) / Rest;
    const double left = 1.0 - u;
    return left * left * (RiseToCentimeters * (1.0 + 2.0 * u) + Tangent * u);
}

SkyCarrierPose SkyCarrierPoseAt(const SkyCarrierPath& path, double seconds) noexcept {
    const double rate = Tau / path.periodSeconds;
    const double angle = seconds * rate + path.phase * Tau;
    const double sine = rocks::math::Sin(angle);
    const double cosine = rocks::math::Cos(angle);
    const rocks::Vec3d& a = path.amplitude;
    SkyCarrierPose pose;
    pose.location =
        path.center + rocks::Vec3d(a.x * cosine, a.y * sine, a.z * rocks::math::Sin(2.0 * angle));
    const rocks::Vec3d velocity(-a.x * sine * rate, a.y * cosine * rate,
                                2.0 * a.z * rocks::math::Cos(2.0 * angle) * rate);
    const rocks::Vec3d acceleration(-a.x * cosine * rate * rate, -a.y * sine * rate * rate, 0.0);
    rocks::Rotator<double> rotation;
    rocks::Vec3d side(0.0, 1.0, 0.0);
    if (path.followsPath) {
        rotation = rocks::Rotator<double>::FromDirection(velocity);
        const double yaw = rocks::math::DegreesToRadians(rotation.yaw);
        side = rocks::Vec3d(-rocks::math::Sin(yaw), rocks::math::Cos(yaw), 0.0);
    } else {
        // 떠다니는 기체는 앞으로 갈 때 기수를 조금 숙인다.
        rotation.pitch =
            -rocks::math::RadiansToDegrees(rocks::math::Atan2(acceleration.x, Gravity));
    }

    // +roll은 오른쪽(+Y) 날개가 내려간다: 오른쪽 가속이면 오른쪽으로 기운다.
    const double lateral =
        acceleration.x * side.x + acceleration.y * side.y + acceleration.z * side.z;
    rotation.roll =
        rocks::math::Clamp(rocks::math::RadiansToDegrees(rocks::math::Atan2(lateral, Gravity)),
                           -MaxBankDegrees, MaxBankDegrees);
    pose.rotation = rotation.ToQuaternion();
    return pose;
}

SkyCarrierMotion::SkyCarrierMotion(rocks::Allocator& allocator) noexcept
    : Actor(allocator), aircraft_(allocator), flybys_(allocator), sortie_(allocator) {
    PrimaryTick().tick = true;
}

rocks::Result<void> SkyCarrierMotion::AddAircraft(rocks::ObjectHandle root,
                                                  const SkyCarrierPath& path) noexcept {
    return aircraft_.TryEmplaceBack(Aircraft{root, path})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddFlyby(rocks::ObjectHandle root) noexcept {
    return flybys_.TryEmplaceBack(Visitor{root, true})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddSortie(rocks::ObjectHandle root) noexcept {
    return sortie_.TryEmplaceBack(Visitor{root, true})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

void SkyCarrierMotion::OnTick(const rocks::TickContext& context) noexcept {
    seconds_ += context.deltaSeconds;
    if (!tourDriven_) {
        lapSeconds_ += context.deltaSeconds;
        riseSeconds_ =
            rocks::math::Min(riseSeconds_ + context.deltaSeconds, SkyCarrierSettledSeconds);
    }

    const bool touring = tourDriven_;
    tourDriven_ = false;
    const double rise = SkyCarrierRiseAt(riseSeconds_);
    if (!ship_.IsNull()) {
        const rocks::Rotator<double> sway(PitchDegrees * Wave(seconds_, PitchPeriod), 0.0,
                                          RollDegrees * Wave(seconds_, RollPeriod));
        const rocks::Vec3d heave(0.0, 0.0, rise + HeaveCentimeters * Wave(seconds_, HeavePeriod));
        Place(ship_, shipLocation_ + heave, sway.ToQuaternion());
    }

    for (const Aircraft& aircraft : aircraft_) {
        SkyCarrierPose pose = SkyCarrierPoseAt(aircraft.path, seconds_);
        if (aircraft.path.risesWithShip) {
            pose.location.z += SkyCarrierRiseAt(riseSeconds_ + aircraft.path.riseLead);
        }

        Place(aircraft.root, pose.location, pose.rotation);
    }

    for (rocks::uint32 wing = 0; wing < flybys_.Size(); ++wing) {
        SkyCarrierPose pose;
        const bool shown = SkyCarrierFlybyAt(shipLocation_, wing, lapSeconds_, pose);
        // 보이기 전에 옮긴다: 지난 자리에서 한 프레임 보이지 않는다.
        if (shown) {
            Place(flybys_[wing].root, pose.location, pose.rotation);
        }

        Show(flybys_[wing], shown);
    }

    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool flying = touring && SkyCarrierTourSortieAt(lapSeconds_, leg, legSeconds);
    for (rocks::uint32 index = 0; index < sortie_.Size(); ++index) {
        if (sortie_[index].root.IsNull()) {
            continue;
        }

        SkyCarrierPose pose;
        const bool shown =
            flying && SkyCarrierSortieAt(shipLocation_, index, leg, legSeconds, pose);
        if (shown) {
            Place(sortie_[index].root, pose.location, pose.rotation);
        }

        Show(sortie_[index], shown);
    }
}

void SkyCarrierMotion::Show(Visitor& visitor, bool shown) noexcept {
    if (visitor.shown == shown) {
        return;
    }

    visitor.shown = shown;
    Check(GetWorld().With<rocks::SceneComponent>(
        visitor.root, [shown](rocks::SceneComponent& component) noexcept {
            component.SetVisibility(shown, true);
        }));
}

void SkyCarrierMotion::Place(rocks::ObjectHandle root, const rocks::Vec3d& location,
                             const rocks::Quatd& rotation) noexcept {
    Check(GetWorld().With<rocks::SceneComponent>(
        root, [&location, &rotation](rocks::SceneComponent& component) noexcept {
            return component.SetWorldLocationAndRotation(location, rotation);
        }));
}

void SkyCarrierMotion::Check(const rocks::Result<void>& moved) noexcept {
    if (!moved && !placeFailed_) {
        rocks::Log::Error(LogSkyCarrier,
                          "The sky carrier demo could not move an aircraft ({Error})",
                          rocks::ErrorCodeName(moved.Error()));
        placeFailed_ = true;
    }
}

} // namespace sandbox
