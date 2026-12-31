#include "SkyCarrierGlide.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 기울기는 이 시간(초) 앞뒤의 가속을 섞고 중력을 이 배로 셈해 정한다. 무거운 기체가 굽이보다 먼저
// 천천히 눕는다.
constexpr double BankSpread = 1.2;
constexpr double BankWeight = 1.25;

// 조절점의 수가 컷의 길이를 덮는지 본다. 모자라면 컷의 끝에서 기체가 멈춘다.
constexpr bool CoversEveryCut() noexcept {
    for (const SkyCarrierGlideCut& cut : SkyCarrierGlideCuts) {
        if (cut.knots.Size() < 4 ||
            static_cast<double>(cut.knots.Size() - 3) * SkyCarrierKnotSeconds < cut.seconds) {
            return false;
        }
    }

    return true;
}

static_assert(CoversEveryCut());

// cut에서 seconds 뒤의 track(강습기, 카메라, 보는 점 가운데 하나)이다(cm).
SkyCarrierSample Along(const SkyCarrierGlideCut& cut, SkyCarrierKnot SkyCarrierGlideKnot::* track,
                       double seconds) noexcept {
    return SkyCarrierAlongKnots(
        cut.knots.Size(),
        [&cut, track](rocks::usize index) noexcept -> const SkyCarrierKnot& {
            return cut.knots[index].*track;
        },
        seconds);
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
    double seconds = 0.0;
    for (rocks::uint32 index = 0; index < rocks::math::Min(cut, SkyCarrierGlideCutCount); ++index) {
        seconds += SkyCarrierGlideCuts[index].seconds;
    }

    return seconds;
}

SkyCarrierPose SkyCarrierGlidePoseAt(double seconds) noexcept {
    const rocks::uint32 index = SkyCarrierGlideCutAt(seconds);
    const SkyCarrierGlideCut& cut = SkyCarrierGlideCuts[index];
    const double local = seconds - SkyCarrierGlideCutStart(index);
    rocks::Vec3d load;
    double total = 0.0;
    for (rocks::int32 step = -SkyCarrierBankSamples; step <= SkyCarrierBankSamples; ++step) {
        const double weight = SkyCarrierBankWeight(step);
        const double at = local + BankSpread * step / SkyCarrierBankSamples;
        load = load + Along(cut, &SkyCarrierGlideKnot::lifter, at).acceleration * weight;
        total += weight;
    }

    load = load * (1.0 / total);
    load.z = BankWeight * SkyCarrierGravity;
    const SkyCarrierSample sample = Along(cut, &SkyCarrierGlideKnot::lifter, local);
    SkyCarrierPose pose;
    pose.location = ToWorld(sample.location);
    pose.rotation = SkyCarrierFacing(SkyCarrierDirection(sample.velocity), load);
    return pose;
}

ShowcaseTourPose SkyCarrierGlideCameraAt(double seconds) noexcept {
    const rocks::uint32 index = SkyCarrierGlideCutAt(seconds);
    const SkyCarrierGlideCut& cut = SkyCarrierGlideCuts[index];
    const double local = seconds - SkyCarrierGlideCutStart(index);
    rocks::Vec3d eye = Along(cut, &SkyCarrierGlideKnot::camera, local).location;
    rocks::Vec3d target = Along(cut, &SkyCarrierGlideKnot::aim, local).location;
    if (cut.frame == SkyCarrierGlideFrame::Lifter) {
        const SkyCarrierSample lifter = Along(cut, &SkyCarrierGlideKnot::lifter, local);
        eye = lifter.location + FromHeading(lifter.velocity, eye);
        target = lifter.location + FromHeading(lifter.velocity, target);
    }

    ShowcaseTourPose camera;
    camera.location = ToWorld(eye);
    camera.rotation = rocks::Rotator<double>::FromDirection(target - eye);
    camera.fieldOfView = cut.fieldOfView;
    return camera;
}

} // namespace sandbox
