#include "SkyCarrierGlide.h"

#include "SkyCarrierGlidePath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 물가 컷이다. 카메라가 땅에 서 있어 자리가 골짜기 좌표다.
constexpr rocks::uint32 ShoreCut = 2;

// 기울기는 이 시간(초) 앞뒤의 가속을 섞고 중력을 이 배로 셈해 정한다. 무거운 기체가 굽이보다 먼저
// 천천히 눕는다.
constexpr double BankSpread = 1.2;
constexpr double BankWeight = 1.25;

static_assert(sizeof(SkyCarrierGlideAims) / sizeof(SkyCarrierGlideAims[0]) ==
              SkyCarrierGlideCutCount);
static_assert(sizeof(SkyCarrierGlideCutBars) / sizeof(SkyCarrierGlideCutBars[0]) ==
              SkyCarrierGlideCutCount);
static_assert(sizeof(SkyCarrierGlideFieldsOfView) / sizeof(SkyCarrierGlideFieldsOfView[0]) ==
              SkyCarrierGlideCutCount);

// cut에서 seconds 뒤의 강습기 자리다(골짜기 cm).
SkyCarrierSample PathAt(rocks::uint32 cut, double seconds) noexcept {
    switch (cut) {
    case 0:
        return SkyCarrierAlong(SkyCarrierGlideCloudPath, seconds);
    case 1:
        return SkyCarrierAlong(SkyCarrierGlideRidgePath, seconds);
    case ShoreCut:
        return SkyCarrierAlong(SkyCarrierGlideShorePath, seconds);
    case 3:
        return SkyCarrierAlong(SkyCarrierGlideForestPath, seconds);
    default:
        return SkyCarrierAlong(SkyCarrierGlideClimbPath, seconds);
    }
}

// cut에서 seconds 뒤의 카메라 조절점이다(cm). 물가 컷은 골짜기 좌표이고 나머지는 강습기에서 본 (앞,
// 오른쪽, 위)다.
rocks::Vec3d CameraAt(rocks::uint32 cut, double seconds) noexcept {
    switch (cut) {
    case 0:
        return SkyCarrierAlong(SkyCarrierGlideCloudCamera, seconds).location;
    case 1:
        return SkyCarrierAlong(SkyCarrierGlideRidgeCamera, seconds).location;
    case ShoreCut:
        return SkyCarrierAlong(SkyCarrierGlideShoreCamera, seconds).location;
    case 3:
        return SkyCarrierAlong(SkyCarrierGlideForestCamera, seconds).location;
    default:
        return SkyCarrierAlong(SkyCarrierGlideClimbCamera, seconds).location;
    }
}

// 땅의 모서리에서 잰 자리를 땅의 가운데에서 잰 자리로 바꾼다(cm).
rocks::Vec3d ToWorld(const rocks::Vec3d& valley) noexcept {
    constexpr double Half = SkyCarrierValleyExtent * 0.5 * SkyCarrierCentimeters;
    return valley - rocks::Vec3d(Half, Half, 0.0);
}

// 나는 방향을 앞으로 하는 수평 좌표(앞, 오른쪽, 위)를 월드 방향으로 돌린다.
rocks::Vec3d FromHeading(const rocks::Vec3d& velocity, const rocks::Vec3d& value) noexcept {
    const rocks::Vec3d ahead = SkyCarrierDirection(rocks::Vec3d(velocity.x, velocity.y, 0.0));
    return ahead * value.x + rocks::Vec3d(-ahead.y, ahead.x, 0.0) * value.y +
           rocks::Vec3d(0.0, 0.0, value.z);
}

} // namespace

rocks::Vec3d SkyCarrierValleyToWorld(const rocks::Vec3d& metres) noexcept {
    return ToWorld(metres * SkyCarrierCentimeters);
}

rocks::uint32 SkyCarrierGlideCutAt(double seconds) noexcept {
    rocks::uint32 cut = 0;
    while (cut + 1 < SkyCarrierGlideCutCount && seconds >= SkyCarrierGlideCutStart(cut + 1)) {
        ++cut;
    }

    return cut;
}

double SkyCarrierGlideCutStart(rocks::uint32 cut) noexcept {
    return cut < SkyCarrierGlideCutCount ? SkyCarrierGlideCutBars[cut] * SkyCarrierGlideBarSeconds
                                         : SkyCarrierGlideSeconds;
}

SkyCarrierPose SkyCarrierGlidePoseAt(double seconds) noexcept {
    const rocks::uint32 cut = SkyCarrierGlideCutAt(seconds);
    const double local = seconds - SkyCarrierGlideCutStart(cut);
    rocks::Vec3d load;
    double total = 0.0;
    for (rocks::int32 step = -SkyCarrierBankSamples; step <= SkyCarrierBankSamples; ++step) {
        const double weight = SkyCarrierBankWeight(step);
        load = load +
               PathAt(cut, local + BankSpread * step / SkyCarrierBankSamples).acceleration * weight;
        total += weight;
    }

    load = load * (1.0 / total);
    load.z = BankWeight * SkyCarrierGravity;
    const SkyCarrierSample sample = PathAt(cut, local);
    SkyCarrierPose pose;
    pose.location = ToWorld(sample.location);
    pose.rotation = SkyCarrierFacing(SkyCarrierDirection(sample.velocity), load);
    return pose;
}

ShowcaseTourPose SkyCarrierGlideCameraAt(double seconds) noexcept {
    const rocks::uint32 cut = SkyCarrierGlideCutAt(seconds);
    const double local = seconds - SkyCarrierGlideCutStart(cut);
    const SkyCarrierSample lifter = PathAt(cut, local);
    const SkyCarrierKnot& aim = SkyCarrierGlideAims[cut];
    const rocks::Vec3d place = CameraAt(cut, local);
    const rocks::Vec3d eye =
        cut == ShoreCut ? place : lifter.location + FromHeading(lifter.velocity, place);
    const rocks::Vec3d target =
        lifter.location +
        FromHeading(lifter.velocity, rocks::Vec3d(aim.x, aim.y, aim.z) * SkyCarrierCentimeters);
    ShowcaseTourPose camera;
    camera.location = ToWorld(eye);
    camera.rotation = rocks::Rotator<double>::FromDirection(target - eye);
    camera.fieldOfView = SkyCarrierGlideFieldsOfView[cut];
    return camera;
}

} // namespace sandbox
