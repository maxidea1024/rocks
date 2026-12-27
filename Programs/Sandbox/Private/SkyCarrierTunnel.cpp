#include "SkyCarrierTunnel.h"

#include "SkyCarrierTunnelPath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

namespace {

constexpr rocks::uint32 TubeCount = sizeof(SkyCarrierTubes) / sizeof(SkyCarrierTubes[0]);
// 터널 토막 하나의 시간(초)이다(4분의 1박).
constexpr double StationSeconds = SkyCarrierBeatSeconds / 4.0;
// 토막 메시의 길이와 터널의 안쪽 반지름(cm)이다(stage_tunnel.py LENGTH·CLEAR).
constexpr double ModuleLength = SkyCarrierTunnelSpeed * StationSeconds;
constexpr double ClearRadius = 1700.0;
// 띄우는 덕트는 이 토막마다 한 쌍이다.
constexpr rocks::int32 LiftSpacing = 12;
constexpr rocks::int32 LiftFirst = 6;

// 입구를 지나며 안으로 바뀌는 거리(cm)다. 음수는 입구 바깥이다.
constexpr double ShadeStart = -2000.0;
constexpr double ShadeEnd = 2500.0;

// 기울기는 이 시간(초) 앞뒤의 가속을 섞어 정한다: 굽이보다 먼저 천천히 눕는다. 중력은 이 배로
// 셈해 덜 기운다.
constexpr double BankSpread = 1.3;
constexpr double BankWeight = 11.0;

// 앞서 나는 기체는 이만큼(초) 앞서고 터널 안에서 이 거리(cm)로 빙글 돈다.
constexpr double WingLead = 0.24;
constexpr double WingOffset = 560.0;
constexpr double WingTurnSeconds = 4.6;

// 쫓는 카메라다: 기체를 이만큼(cm) 뒤에서 이만큼(cm) 위로 따르고 앞(초)을 본다. 기체가 기우는
// 만큼의 일부만 함께 기운다. 불이 붙으면 기체가 이만큼(cm) 더 달아났다가 되잡힌다.
constexpr double ChaseBack = 2050.0;
constexpr double ChaseSlip = 1500.0;
constexpr double ChaseUp = 390.0;
constexpr double ChaseAhead = 0.22;
constexpr double ChaseBankShare = 0.45;
// 시야(도)는 빨라지면서 이만큼 넓어진다: 벽이 가장자리로 쏟아진다.
constexpr double ChaseFieldOfView = 80.0;
constexpr double RushFieldOfView = 22.0;
// 제 속도로 나는 동안 화면이 잘게 떨리는 크기(도)와 빠르기(라디안/초)다.
constexpr double ShakeDegrees = 0.10;
constexpr double ShakePitchRate = 61.0;
constexpr double ShakeYawRate = 47.0;

// 애프터버너는 가속보다 이만큼(초) 먼저 붙고, 붙는 순간 커졌다가 이 시간(초)에 지키는 세기로
// 가라앉는다.
constexpr double BurnerLead = 0.1;
constexpr double BurnerRise = 0.08;
constexpr double BurnerHeld = 0.5;
constexpr double BurnerSurge = 0.8;
constexpr double BurnerSettle = 0.35;

// 등이 지나가는 세기가 잦아드는 빠르기다(반 박에 e의 -4제곱).
constexpr double LampDecay = 4.0;

// 거리를 고를 때 쓰는 처음 값(cm)이다.
constexpr double FarAway = 1.0e12;

constexpr double Tau = 6.283185307179586;

// 장면이 시작하기 전은 곧게 잇는다: 뒤에서 쫓는 카메라가 첫 순간부터 제 거리에 있다.
SkyCarrierSample Along(double seconds) noexcept {
    SkyCarrierSample sample =
        SkyCarrierAlong(SkyCarrierTunnelPath, seconds, SkyCarrierTunnelKnotSeconds);
    sample.location = sample.location + sample.velocity * rocks::math::Min(seconds, 0.0);
    return sample;
}

// 첫 마디 선에서 4분의 1박을 세어 station번째 자리의 시각(초)이다.
constexpr double StationAt(rocks::int32 station) noexcept {
    return SkyCarrierTunnelFirstBar + StationSeconds * station;
}

// 터널 하나의 부품 수다: 토막, 그 사이와 양 끝의 고리, 입구 둘, 덕트다.
constexpr rocks::int32 LiftsOf(const SkyCarrierTube& tube) noexcept {
    return (tube.last - tube.first - LiftFirst - 1) / LiftSpacing + 1;
}

constexpr rocks::int32 PartsOf(const SkyCarrierTube& tube) noexcept {
    return 2 * (tube.last - tube.first) + 3 + LiftsOf(tube);
}

// 가속이 진행된 몫이다(0–1).
double RushAt(double seconds) noexcept {
    return rocks::math::SmoothStep(SkyCarrierTunnelBurnStart, SkyCarrierTunnelBurnEnd, seconds);
}

// 카메라가 기체를 뒤따르는 시간(초)이다. 거리로 정하므로 빨라져도 기체의 크기가 그대로다.
double ChaseLagAt(double seconds) noexcept {
    const double rush = RushAt(seconds);
    const double back = ChaseBack + ChaseSlip * 4.0 * rush * (1.0 - rush);
    return back / Along(seconds).velocity.Length();
}

struct Frame {
    rocks::Vec3d location;
    rocks::Vec3d forward;
    rocks::Vec3d up;
};

// 기체의 축이다. 위쪽은 느끼는 무게의 반대쪽으로 기운다.
Frame FrameAt(double seconds) noexcept {
    const SkyCarrierSample sample = Along(seconds);
    Frame frame;
    frame.location = sample.location;
    frame.forward = SkyCarrierDirection(sample.velocity);
    rocks::Vec3d load;
    for (rocks::int32 step = -SkyCarrierBankSamples; step <= SkyCarrierBankSamples; ++step) {
        const double at = seconds + BankSpread * step / SkyCarrierBankSamples;
        load = load +
               (Along(at).acceleration + rocks::Vec3d(0.0, 0.0, BankWeight * SkyCarrierGravity)) *
                   SkyCarrierBankWeight(step);
    }

    frame.up = SkyCarrierDirection(load - frame.forward * rocks::Dot(load, frame.forward));
    return frame;
}

// station의 자리에서 다음 자리를 보는 자세다. 터널은 기울지 않는다(바닥이 수평이다).
SkyCarrierPose StationPose(const rocks::Vec3d& origin, rocks::int32 station,
                           double& stretch) noexcept {
    const rocks::Vec3d from = Along(StationAt(station)).location;
    const rocks::Vec3d span = Along(StationAt(station + 1)).location - from;
    stretch = span.Length() / ModuleLength;
    return SkyCarrierPose{origin + from,
                          SkyCarrierFacing(SkyCarrierDirection(span), rocks::Vec3d(0.0, 0.0, 1.0))};
}

// 고리는 두 토막이 만나는 각의 가운데를 본다.
SkyCarrierPose JointPose(const rocks::Vec3d& origin, rocks::int32 station) noexcept {
    const SkyCarrierSample sample = Along(StationAt(station));
    return SkyCarrierPose{
        origin + sample.location,
        SkyCarrierFacing(SkyCarrierDirection(sample.velocity), rocks::Vec3d(0.0, 0.0, 1.0))};
}

SkyCarrierTunnelMesh WallAt(rocks::int32 station) noexcept {
    for (const SkyCarrierTube& open : SkyCarrierOpenTubes) {
        if (station >= open.first && station < open.last) {
            return SkyCarrierTunnelMesh::Open;
        }
    }

    // 두 벽이 규칙 없이 섞여 보이는 차례다.
    return station * 7 / 3 % 2 == 0 ? SkyCarrierTunnelMesh::WallA : SkyCarrierTunnelMesh::WallB;
}

SkyCarrierTunnelMesh LampOf(rocks::uint32 tube) noexcept {
    constexpr SkyCarrierTunnelMesh Lamps[] = {SkyCarrierTunnelMesh::LampAmber,
                                              SkyCarrierTunnelMesh::LampWhite,
                                              SkyCarrierTunnelMesh::LampRed};
    static_assert(sizeof(Lamps) / sizeof(Lamps[0]) == TubeCount);
    return Lamps[tube];
}

} // namespace

rocks::uint32 SkyCarrierTunnelPartCount() noexcept {
    rocks::int32 count = 0;
    for (const SkyCarrierTube& tube : SkyCarrierTubes) {
        count += PartsOf(tube);
    }

    return static_cast<rocks::uint32>(count);
}

SkyCarrierTunnelPart SkyCarrierTunnelPartAt(const rocks::Vec3d& origin,
                                            rocks::uint32 index) noexcept {
    auto left = static_cast<rocks::int32>(index);
    rocks::uint32 number = 0;
    while (number + 1 < TubeCount && left >= PartsOf(SkyCarrierTubes[number])) {
        left -= PartsOf(SkyCarrierTubes[number]);
        ++number;
    }

    const SkyCarrierTube& tube = SkyCarrierTubes[number];
    const rocks::int32 modules = tube.last - tube.first;
    SkyCarrierTunnelPart part;
    if (left < modules) {
        const rocks::int32 station = tube.first + left;
        part.mesh = WallAt(station);
        part.pose = StationPose(origin, station, part.stretch);
        return part;
    }

    left -= modules;
    if (left <= modules) {
        const rocks::int32 station = tube.first + left;
        part.mesh = left % 2 == 0 ? LampOf(number) : SkyCarrierTunnelMesh::Collar;
        part.pose = JointPose(origin, station);
        return part;
    }

    left -= modules + 1;
    if (left < 2) {
        // 입구 메시는 뒤(-X)로 벌어진다. 나가는 쪽은 돌려 세운다.
        part.mesh = SkyCarrierTunnelMesh::Mouth;
        part.pose = JointPose(origin, left == 0 ? tube.first : tube.last);
        if (left == 1) {
            part.pose.rotation =
                part.pose.rotation * rocks::Rotator<double>(0.0, 180.0, 0.0).ToQuaternion();
        }

        return part;
    }

    double stretch = 1.0;
    part.mesh = SkyCarrierTunnelMesh::Lift;
    part.pose = StationPose(origin, tube.first + LiftFirst + (left - 2) * LiftSpacing, stretch);
    // 토막의 가운데에 매단다.
    part.pose.location =
        part.pose.location +
        part.pose.rotation.RotateVector(rocks::Vec3d(ModuleLength * stretch * 0.5, 0.0, 0.0));
    return part;
}

SkyCarrierTunnelPlace SkyCarrierTunnelPlaceOf(const rocks::Vec3d& local) noexcept {
    SkyCarrierTunnelPlace place;
    place.distance = FarAway;
    for (const SkyCarrierTube& tube : SkyCarrierTubes) {
        rocks::int32 nearest = tube.first;
        double best = -1.0;
        for (rocks::int32 station = tube.first; station <= tube.last; ++station) {
            const double distance = (Along(StationAt(station)).location - local).Length();
            if (best < 0.0 || distance < best) {
                best = distance;
                nearest = station;
            }
        }

        place.distance = rocks::math::Min(place.distance, best);
        const SkyCarrierSample at = Along(StationAt(nearest));
        const rocks::Vec3d forward = SkyCarrierDirection(at.velocity);
        const rocks::Vec3d away = local - at.location;
        const double ahead = rocks::Dot(away, forward);
        if ((away - forward * ahead).Length() > ClearRadius) {
            continue;
        }

        const double along = (nearest - tube.first) * ModuleLength + ahead;
        const double depth =
            rocks::math::Min(along, (tube.last - tube.first) * ModuleLength - along);
        place.inside =
            rocks::math::Max(place.inside, rocks::math::SmoothStep(ShadeStart, ShadeEnd, depth));
    }

    return place;
}

double SkyCarrierLampPulse(double seconds) noexcept {
    const double stations =
        (seconds - ChaseLagAt(seconds) - SkyCarrierTunnelFirstBar) / StationSeconds;
    for (const SkyCarrierTube& tube : SkyCarrierTubes) {
        if (stations >= tube.first && stations <= tube.last) {
            return rocks::platform::PlatformMath::Exp(-LampDecay *
                                                      rocks::math::Fmod(stations * 0.5, 1.0));
        }
    }

    return 0.0;
}

SkyCarrierPose SkyCarrierTunnelPoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept {
    const double at = index == 0 ? seconds : seconds + WingLead;
    const Frame frame = FrameAt(at);
    SkyCarrierPose pose;
    pose.location = origin + frame.location;
    pose.rotation = SkyCarrierFacing(frame.forward, frame.up);
    if (index == 0) {
        return pose;
    }

    const double angle = Tau * at / WingTurnSeconds;
    pose.location = pose.location + pose.rotation.RotateVector(
                                        rocks::Vec3d(0.0, WingOffset * rocks::math::Cos(angle),
                                                     WingOffset * rocks::math::Sin(angle)));
    return pose;
}

double SkyCarrierTunnelBurnerAt(double seconds) noexcept {
    const double past = seconds - SkyCarrierTunnelBurnStart + BurnerLead;
    if (past <= 0.0) {
        return 0.0;
    }

    return rocks::math::SmoothStep(0.0, BurnerRise, past) *
           (BurnerHeld + BurnerSurge * rocks::platform::PlatformMath::Exp(-past / BurnerSettle));
}

ShowcaseTourPose SkyCarrierTunnelCameraAt(const rocks::Vec3d& origin, double seconds) noexcept {
    const Frame follow = FrameAt(seconds - ChaseLagAt(seconds));
    const rocks::Vec3d up = SkyCarrierDirection(
        rocks::Vec3d(0.0, 0.0, 1.0) * (1.0 - ChaseBankShare) + follow.up * ChaseBankShare);
    const rocks::Vec3d eye = follow.location + up * ChaseUp;
    const rocks::Vec3d target = Along(seconds + ChaseAhead).location;
    ShowcaseTourPose camera;
    camera.location = origin + eye;
    // 단위 회전이라 실패하지 않는다.
    const auto rotation = rocks::Rotator<double>::TryFromQuaternion(
        SkyCarrierFacing(SkyCarrierDirection(target - eye), up));
    if (rotation) {
        camera.rotation = rotation.Value();
    }

    const double rush = RushAt(seconds);
    camera.rotation.pitch += ShakeDegrees * rush * rocks::math::Sin(seconds * ShakePitchRate);
    camera.rotation.yaw += ShakeDegrees * rush * rocks::math::Sin(seconds * ShakeYawRate);
    camera.fieldOfView = ChaseFieldOfView + RushFieldOfView * rush;
    return camera;
}

} // namespace sandbox
