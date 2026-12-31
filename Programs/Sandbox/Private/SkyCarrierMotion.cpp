#include "SkyCarrierMotion.h"

#include "SkyCarrierCatapult.h"
#include "SkyCarrierCourse.h"
#include "SkyCarrierFlyby.h"
#include "SkyCarrierGlide.h"
#include "SkyCarrierSortie.h"
#include "SkyCarrierTour.h"
#include "SkyCarrierTunnel.h"
#include "SkyCarrierTurrets.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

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

// 지난 고리가 퍼지며 사라지는 시간(초)과 끝의 배율이다.
constexpr double BurstSeconds = 0.5;
constexpr double BurstGrowth = 1.1;
// 박자마다 고리가 부푸는 비율이다.
constexpr double RingPulse = 0.05;
// 조여드는 고리는 지나기 이만큼의 박 전에 나타나고, 박마다 이만큼 작아져 지나는 순간 고리에
// 겹친다.
constexpr double ApproachBeats = 4.0;
constexpr double ApproachGrowth = 0.45;

// 이함하는 강습기가 항모의 흔들림을 온전히 타는 끝과 다 벗어나는 시각(초)이다.
constexpr double SwayHeld = 7.5;
constexpr double SwayGone = 12.0;

double Wave(double seconds, double period) noexcept {
    return rocks::math::Sin(seconds * Tau / period);
}

// 조종면과 계기를 정할 앞뒤 자세다. poseAt(시각, 자세)는 그 시각에 날고 있지 않으면 거짓이다.
// 장면의 양 끝에서는 세 시각을 안쪽으로 밀어 간격을 지킨다: 빈 자리를 지금 자세로 채우면 속력이
// 절반으로, 가속이 수십 g로 나온다.
template <class PoseAt>
void SampleAround(const PoseAt& poseAt, double seconds, const SkyCarrierPose& middle,
                  SkyCarrierPose (&around)[3]) noexcept {
    for (const double shift : {0.0, SkyCarrierSteerStep, -SkyCarrierSteerStep}) {
        const double centre = seconds + shift;
        if (poseAt(centre - SkyCarrierSteerStep, around[0]) && poseAt(centre, around[1]) &&
            poseAt(centre + SkyCarrierSteerStep, around[2])) {
            return;
        }
    }

    around[0] = middle;
    around[1] = middle;
    around[2] = middle;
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
    : Actor(allocator), aircraft_(allocator), flybys_(allocator), sortie_(allocator),
      parked_(allocator), catapult_(allocator), crew_(allocator), crewWind_(allocator),
      rings_(allocator), turrets_(allocator) {
    PrimaryTick().tick = true;
}

rocks::Result<void> SkyCarrierMotion::AddAircraft(const SkyCarrierRig& rig,
                                                  const SkyCarrierPath& path) noexcept {
    return aircraft_.TryEmplaceBack(Aircraft{rig, path})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddFlyby(const SkyCarrierRig& rig) noexcept {
    return flybys_.TryEmplaceBack(Visitor{rig, true})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddSortie(const SkyCarrierRig& rig) noexcept {
    const rocks::usize index = sortie_.Size();
    if (!sortie_.TryEmplaceBack(Visitor{rig, true})) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
    }

    if (rig.root.IsNull()) {
        return rocks::Result<void>::Success();
    }

    // 0번은 조종석을 보여 주고 1번은 링 코스 끝에서 도약한다.
    return index == 0   ? panel_.Create(GetWorld(), rig.glass, rig.root)
           : index == 1 ? boost_.SetJet(GetWorld(), rig)
                        : rocks::Result<void>::Success();
}

rocks::Result<void> SkyCarrierMotion::AddBoostWave(rocks::ObjectHandle mesh) noexcept {
    return boost_.AddWave(GetWorld(), mesh);
}

rocks::Result<void> SkyCarrierMotion::SetBoostVapor(rocks::ObjectHandle mesh) noexcept {
    return boost_.SetVapor(GetWorld(), mesh);
}

rocks::Result<void> SkyCarrierMotion::AddParked(const SkyCarrierRig& rig) noexcept {
    return parked_.TryEmplaceBack(rig)
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddCatapult(const SkyCarrierRig& wheels,
                                                  const SkyCarrierRig& clean) noexcept {
    return catapult_.TryEmplaceBack(Visitor{wheels, true}) &&
                   catapult_.TryEmplaceBack(Visitor{clean, true})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddCrew(rocks::ObjectHandle mesh) noexcept {
    if (auto dressed = crewWind_.Add(GetWorld(), mesh); !dressed) {
        return dressed;
    }

    return crew_.TryEmplaceBack(mesh) ? rocks::Result<void>::Success()
                                      : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddTurret(rocks::ObjectHandle house,
                                                rocks::ObjectHandle guns) noexcept {
    return turrets_.TryEmplaceBack(Turret{house, guns})
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierMotion::AddRing(rocks::ObjectHandle root) noexcept {
    SkyCarrierRig rig;
    rig.root = root;
    return rings_.TryEmplaceBack(Visitor{rig, true})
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
    const SkyCarrierPose ship = PlaceShip();
    for (rocks::uint32 index = 0; index < aircraft_.Size(); ++index) {
        Aircraft& aircraft = aircraft_[index];
        const auto poseAt = [&aircraft, this](double seconds, SkyCarrierPose& pose) noexcept {
            pose = SkyCarrierPoseAt(aircraft.path, seconds);
            if (aircraft.path.risesWithShip) {
                pose.location.z += SkyCarrierRiseAt(riseSeconds_ + aircraft.path.riseLead);
            }

            return true;
        };
        SkyCarrierPose around[3];
        SkyCarrierPose pose;
        (void)poseAt(seconds_, pose);
        SampleAround(poseAt, seconds_, pose, around);
        Place(aircraft.rig.root, pose.location, pose.rotation);
        Check(aircraft.rig.Apply(GetWorld(),
                                 SkyCarrierSteer(aircraft.rig.airframe, around, seconds_, index)));
    }

    for (SkyCarrierRig& rig : parked_) {
        Check(rig.Apply(GetWorld(), SkyCarrierParkedControls(lapSeconds_)));
    }

    UpdateFlybys();
    UpdateDeck(ship);
    UpdateSortie(touring, ship);
}

SkyCarrierPose SkyCarrierMotion::ShipPoseAt(double seconds) const noexcept {
    const rocks::Rotator<double> sway(PitchDegrees * Wave(seconds, PitchPeriod), 0.0,
                                      RollDegrees * Wave(seconds, RollPeriod));
    const rocks::Vec3d heave(
        0.0, 0.0, SkyCarrierRiseAt(riseSeconds_) + HeaveCentimeters * Wave(seconds, HeavePeriod));
    SkyCarrierPose ship;
    ship.location = shipLocation_ + heave;
    ship.rotation = sway.ToQuaternion();
    return ship;
}

SkyCarrierPose SkyCarrierMotion::PlaceShip() noexcept {
    const SkyCarrierPose ship = ShipPoseAt(seconds_);
    if (!ship_.IsNull()) {
        Place(ship_, ship.location, ship.rotation);
    }

    return ship;
}

void SkyCarrierMotion::UpdateFlybys() noexcept {
    for (rocks::uint32 wing = 0; wing < flybys_.Size(); ++wing) {
        Visitor& visitor = flybys_[wing];
        const auto poseAt = [this, wing](double seconds, SkyCarrierPose& pose) noexcept {
            return SkyCarrierFlybyAt(shipLocation_, wing, seconds, pose);
        };
        SkyCarrierPose pose;
        const bool shown = poseAt(lapSeconds_, pose);
        // 보이기 전에 옮긴다: 지난 자리에서 한 프레임 보이지 않는다.
        if (shown) {
            SkyCarrierPose around[3];
            SampleAround(poseAt, lapSeconds_, pose, around);
            Place(visitor.rig.root, pose.location, pose.rotation);
            Check(visitor.rig.Apply(
                GetWorld(), SkyCarrierSteer(visitor.rig.airframe, around, lapSeconds_, wing)));
        }

        Show(visitor, shown);
    }
}

void SkyCarrierMotion::UpdateDeck(const SkyCarrierPose& ship) noexcept {
    const double seconds = SkyCarrierDeckSecondsAt(lapSeconds_);
    SkyCarrierCatapultState jet;
    const bool shown = SkyCarrierCatapultAt(seconds, jet);
    for (rocks::uint32 index = 0; index < catapult_.Size(); ++index) {
        Visitor& visitor = catapult_[index];
        if (visitor.rig.root.IsNull()) {
            continue;
        }

        // 숨은 쪽도 함께 옮긴다: 바퀴를 접는 프레임에 지난 자리에서 보이지 않는다.
        if (shown) {
            Place(visitor.rig.root, ship.location + ship.rotation.RotateVector(jet.pose.location),
                  ship.rotation * jet.pose.rotation);
            Check(visitor.rig.Apply(GetWorld(), jet.controls));
        }

        Show(visitor, shown && jet.wheels == (index == 0));
    }

    for (const rocks::ObjectHandle& member : crew_) {
        Check(GetWorld().With<rocks::SkeletalMeshComponent>(
            member, [seconds](rocks::SkeletalMeshComponent& component) noexcept {
                return component.SetPosition(static_cast<float>(seconds), false);
            }));
    }

    Check(crewWind_.Update(GetWorld(), seconds));
}

void SkyCarrierMotion::UpdateSortie(bool touring, const SkyCarrierPose& ship) noexcept {
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool flying = touring && SkyCarrierTourSortieAt(tourSeconds_, leg, legSeconds);
    rocks::Vec3d target;
    bool targeted = false;
    for (rocks::uint32 index = 0; index < sortie_.Size(); ++index) {
        Visitor& visitor = sortie_[index];
        if (visitor.rig.root.IsNull()) {
            continue;
        }

        // 활공은 컷마다 경로가 따로라, 다른 컷의 자리로 가속을 셈하지 않는다.
        const auto poseAt = [this, index, leg, legSeconds](double seconds,
                                                           SkyCarrierPose& pose) noexcept {
            return (leg != SkyCarrierSortieLeg::Glide ||
                    SkyCarrierGlideCutAt(seconds) == SkyCarrierGlideCutAt(legSeconds)) &&
                   SkyCarrierSortieAt(shipLocation_, index, leg, seconds, pose);
        };
        SkyCarrierPose pose;
        const bool shown = flying && poseAt(legSeconds, pose);
        if (shown) {
            SkyCarrierPose around[3];
            SampleAround(poseAt, legSeconds, pose, around);
            SkyCarrierControls controls =
                SkyCarrierSteer(visitor.rig.airframe, around, legSeconds, index);
            if (leg == SkyCarrierSortieLeg::Launch) {
                SkyCarrierLaunchControls(legSeconds, pose.location.z - shipLocation_.z, controls);
                // 갑판에 있는 동안 항모와 함께 흔들리고, 떠오르며 서서히 벗어난다.
                const double held = 1.0 - rocks::math::SmoothStep(SwayHeld, SwayGone, legSeconds);
                const rocks::Vec3d local = pose.location - shipLocation_;
                const rocks::Vec3d carried = ship.location + ship.rotation.RotateVector(local);
                pose.location = pose.location + (carried - pose.location) * held;
                pose.rotation =
                    rocks::Slerp(rocks::Quatd::Identity(), ship.rotation, held) * pose.rotation;
            }

            if (leg == SkyCarrierSortieLeg::Course && index == 1) {
                const double burner = SkyCarrierBurnerAt(legSeconds);
                controls.burner = static_cast<float>(burner);
                controls.throttle =
                    burner > 0.0 ? 1.0f
                                 : controls.throttle *
                                       static_cast<float>(1.0 - SkyCarrierGatherAt(legSeconds));
            }

            if (leg == SkyCarrierSortieLeg::Tunnel) {
                const double burner = SkyCarrierTunnelBurnerAt(legSeconds);
                controls.burner = static_cast<float>(burner);
                controls.throttle = burner > 0.0 ? 1.0f : controls.throttle;
            }

            Place(visitor.rig.root, pose.location, pose.rotation);
            Check(visitor.rig.Apply(GetWorld(), controls));
            if (index == 0) {
                Check(panel_.Update(GetWorld(), pose, around, ship.location, controls));
            }
        }

        // 포탑은 링 코스를 도는 전투기(1번)를 겨눈다.
        if (shown && index == 1 && leg == SkyCarrierSortieLeg::Course) {
            target = pose.location - shipLocation_;
            targeted = true;
        }

        Show(visitor, shown);
    }

    const double course = flying && leg == SkyCarrierSortieLeg::Course ? legSeconds : -1.0;
    UpdateRings(course);
    Check(boost_.Update(GetWorld(), shipLocation_, course));
    AimTurrets(targeted ? &target : nullptr);
}

void SkyCarrierMotion::UpdateRings(double seconds) noexcept {
    if (rings_.Size() != SkyCarrierRingSlots) {
        return;
    }

    if (seconds < 0.0) {
        for (Visitor& ring : rings_) {
            Show(ring, false);
        }

        return;
    }

    const rocks::uint32 passed = SkyCarrierRingsPassed(seconds);
    const double pulse = 1.0 + RingPulse * SkyCarrierBeatPulse(seconds);
    for (rocks::uint32 index = 0; index < SkyCarrierCourseRings; ++index) {
        const bool shown = index > passed;
        // 숨은 고리의 자리는 구하지 않는다(경로를 여러 번 훑는다).
        const SkyCarrierRing ring =
            shown ? SkyCarrierRingAt(shipLocation_, index) : SkyCarrierRing{};
        PlaceRing(index, shown, ring.pose, ring.radius * pulse);
    }

    // 다음 고리, 조여드는 고리, 지난 고리는 각각 둘을 번갈아 쓴다. 쉬는 쪽을 다음 자리에 숨긴 채
    // 미리 옮겨 두므로, 자리를 건너뛴 이동이 모션 블러로 번져 보이지 않는다.
    const auto place = [this, seconds, pulse, passed](rocks::uint32 index) noexcept {
        const rocks::uint32 slot = SkyCarrierCourseRings + index % 2;
        if (index >= SkyCarrierCourseRings) {
            PlaceRing(slot, false, SkyCarrierPose{}, 1.0);
            PlaceRing(slot + 2, false, SkyCarrierPose{}, 1.0);
            return;
        }

        const SkyCarrierRing ring = SkyCarrierRingAt(shipLocation_, index);
        const bool next = index == passed;
        const double beats = (ring.seconds - seconds) / SkyCarrierBeatSeconds;
        PlaceRing(slot, next, ring.pose, ring.radius * pulse);
        PlaceRing(slot + 2, next && beats <= ApproachBeats, ring.pose,
                  ring.radius * (1.0 + ApproachGrowth * rocks::math::Max(beats, 0.0)));
    };
    place(passed);
    place(passed + 1);

    const auto burst = [this, seconds, passed](rocks::uint32 index) noexcept {
        const SkyCarrierRing ring = SkyCarrierRingAt(shipLocation_, index);
        const double spread = rocks::math::Max((seconds - ring.seconds) / BurstSeconds, 0.0);
        PlaceRing(SkyCarrierCourseRings + 4 + index % 2, index < passed && spread < 1.0, ring.pose,
                  ring.radius * (1.0 + BurstGrowth * spread));
    };
    if (passed > 0) {
        burst(passed - 1);
    }

    if (passed < SkyCarrierCourseRings) {
        burst(passed);
    }
}

void SkyCarrierMotion::PlaceRing(rocks::usize index, bool shown, const SkyCarrierPose& pose,
                                 double radius) noexcept {
    Visitor& ring = rings_[index];
    if (ring.rig.root.IsNull()) {
        return;
    }

    // 숨은 채로도 옮긴다: 보이기 시작할 때 이미 그 자리에 있어야 한다.
    if (shown || index >= SkyCarrierCourseRings) {
        // 고리 메시의 반지름은 1 m다.
        Place(ring.rig.root, pose.location, pose.rotation);
        Check(GetWorld().With<rocks::SceneComponent>(
            ring.rig.root, [radius](rocks::SceneComponent& component) noexcept {
                return component.SetRelativeScale(rocks::Vec3d(radius, radius, radius));
            }));
    }

    Show(ring, shown);
}

void SkyCarrierMotion::AimTurrets(const rocks::Vec3d* visitor) noexcept {
    for (rocks::uint32 index = 0; index < turrets_.Size(); ++index) {
        const Turret& turret = turrets_[index];
        const SkyCarrierAim aim = SkyCarrierAimAt(index, seconds_, visitor);
        const auto turn = [this](rocks::ObjectHandle root, const rocks::Quatd& rotation) noexcept {
            Check(GetWorld().With<rocks::SceneComponent>(
                root, [&rotation](rocks::SceneComponent& component) noexcept {
                    return component.SetRelativeRotation(rotation);
                }));
        };
        turn(turret.house, aim.house);
        turn(turret.guns, aim.guns);
    }
}

void SkyCarrierMotion::Show(Visitor& visitor, bool shown) noexcept {
    if (visitor.shown == shown) {
        return;
    }

    visitor.shown = shown;
    Check(GetWorld().With<rocks::SceneComponent>(
        visitor.rig.root, [shown](rocks::SceneComponent& component) noexcept {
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
