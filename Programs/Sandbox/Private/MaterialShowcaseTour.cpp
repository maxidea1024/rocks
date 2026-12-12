#include "MaterialShowcaseTour.h"
#include "MaterialShowcaseLayout.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace sandbox {

namespace {

// 경로 수치다(Docs/Design/MaterialSystem 20.12절). 단위 cm·초.
// 전경(카메라 시작점)에 머무는 시간이다.
constexpr double OverviewHoldSeconds = 3.0;
// 한 줄(16칸 — 경로 2500 cm) 앞을 지나는 시간이다(전시물 하나에 약 0.84초 — 사용자 요청으로 8칸
// 20초의 3배 빠르기, 20.20절. smootherstep 최고 347 cm/s).
constexpr double RowPassSeconds = 13.5;
// 전경에서 첫 줄 시작 자세로(약 1925 cm — 최고 361 cm/s), 앞 줄 끝에서 다음 줄 시작 자세로(약
// 306 cm) 옮기는 시간이다.
constexpr double FirstRowEnterSeconds = 10.0;
constexpr double RowEnterSeconds = 3.0;
// 마지막 줄 끝에서 전경으로 돌아오는 시간이다(갤러리를 가로지르는 가장 긴 구간 — 약 3427 cm,
// smootherstep 최고 357 cm/s로 showcase_tour::MaxSpeed 아래다).
constexpr double ReturnSeconds = 18.0;
// 도입(20.14·20.20절): 터널 출구로 나아감(900 cm — 최고 338 cm/s), 전경으로 올라감(약 1118 cm —
// 최고 349 cm/s)의 시간이다. 전경 머묾은 따로 두지 않고 되풀이의 전경 머묾(OverviewHoldSeconds)이
// 이어 받는다(전경이 너무 오래 보인다는 사용자 지적). 터널 나아감은 "터널에서 나오는 시간이
// 너무 길다"는 사용자 지적으로 12초에서 줄였다.
constexpr double IntroDollySeconds = 5.0;
constexpr double IntroCraneSeconds = 6.0;
constexpr rocks::uint32 IntroSegmentCount = 2;

// 구간 하나: 시작·끝 자세와 길이다.
struct TourSegment {
    MaterialShowcaseTourPose from;
    MaterialShowcaseTourPose to;
    double seconds = 0.0;
};

// 한 바퀴의 구간 수다: 전경 머묾 하나, 줄마다 들어감·지나감 둘, 돌아옴 하나.
constexpr rocks::uint32 SegmentCount = 2 + 2 * showcase_layout::Rows;

MaterialShowcaseTourPose OverviewPose() noexcept {
    return {rocks::Vec3d(showcase_layout::CameraX, 0.0, showcase_layout::CameraZ),
            rocks::Rotator<double>(showcase_layout::CameraPitchDegrees, 0.0, 0.0),
            showcase_tour::OverviewFieldOfView};
}

// 줄 row 지나감의 시작(first = true) 또는 끝 자세다. 양 끝 칸에서 RowPassInset만큼 안쪽이고,
// 짝수 줄은 −Y에서 +Y로, 홀수 줄은 반대로 지난다(뱀 모양).
MaterialShowcaseTourPose RowPose(rocks::uint32 row, bool first) noexcept {
    const bool leftToRight = row % 2 == 0;
    const bool atMinY = first == leftToRight;
    const double y = atMinY ? showcase_layout::ColumnY(0) + showcase_tour::RowPassInset
                            : showcase_layout::ColumnY(showcase_layout::Columns - 1) -
                                  showcase_tour::RowPassInset;
    const double pitch = -rocks::math::RadiansToDegrees(
        rocks::math::Atan2(showcase_tour::RowViewHeight, showcase_tour::RowViewDistance));
    return {rocks::Vec3d(showcase_layout::RowX(row) - showcase_tour::RowViewDistance, y,
                         showcase_layout::RowBase(row) + showcase_layout::SphereCenterHeight +
                             showcase_tour::RowViewHeight),
            rocks::Rotator<double>(pitch, 0.0, 0.0), showcase_tour::RowFieldOfView};
}

// 터널 안 시작 자세(atExit = false)와 출구 자세(atExit = true)다(정면 +X, 수평).
MaterialShowcaseTourPose TunnelPose(bool atExit) noexcept {
    const double x = atExit ? showcase_layout::TunnelExitX
                            : showcase_layout::TunnelExitX - showcase_tour::IntroStartDepth;
    return {rocks::Vec3d(x, 0.0, showcase_tour::IntroHeight), rocks::Rotator<double>(),
            showcase_tour::IntroFieldOfView};
}

TourSegment IntroSegmentAt(rocks::uint32 index) noexcept {
    if (index == 0) {
        return {TunnelPose(false), TunnelPose(true), IntroDollySeconds};
    }

    return {TunnelPose(true), OverviewPose(), IntroCraneSeconds};
}

TourSegment SegmentAt(rocks::uint32 index) noexcept {
    if (index == 0) {
        return {OverviewPose(), OverviewPose(), OverviewHoldSeconds};
    }

    if (index == SegmentCount - 1) {
        return {RowPose(showcase_layout::Rows - 1, false), OverviewPose(), ReturnSeconds};
    }

    const rocks::uint32 row = (index - 1) / 2;
    if ((index - 1) % 2 == 0) {
        if (row == 0) {
            return {OverviewPose(), RowPose(0, true), FirstRowEnterSeconds};
        }

        return {RowPose(row - 1, false), RowPose(row, true), RowEnterSeconds};
    }

    return {RowPose(row, true), RowPose(row, false), RowPassSeconds};
}

// smootherstep(6t^5 - 15t^4 + 10t^3): 양 끝에서 속도·가속도가 0이다.
double Smootherstep(double t) noexcept {
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

double Lerp(double from, double to, double alpha) noexcept {
    return from + (to - from) * alpha;
}

// 구간 안 local초의 자세다(smootherstep — 위치·회전·시야).
MaterialShowcaseTourPose PoseOnSegment(const TourSegment& segment, double local) noexcept {
    const double alpha = Smootherstep(rocks::math::Clamp(local / segment.seconds, 0.0, 1.0));
    MaterialShowcaseTourPose pose;
    pose.location = segment.from.location + (segment.to.location - segment.from.location) * alpha;
    pose.rotation =
        rocks::Rotator<double>(Lerp(segment.from.rotation.pitch, segment.to.rotation.pitch, alpha),
                               Lerp(segment.from.rotation.yaw, segment.to.rotation.yaw, alpha),
                               Lerp(segment.from.rotation.roll, segment.to.rotation.roll, alpha));
    pose.fieldOfView = Lerp(segment.from.fieldOfView, segment.to.fieldOfView, alpha);
    return pose;
}

} // namespace

double MaterialShowcaseTourSeconds() noexcept {
    return OverviewHoldSeconds + FirstRowEnterSeconds +
           (showcase_layout::Rows - 1) * RowEnterSeconds + showcase_layout::Rows * RowPassSeconds +
           ReturnSeconds;
}

MaterialShowcaseTourPose MaterialShowcaseTourPoseAt(double seconds) noexcept {
    const double length = MaterialShowcaseTourSeconds();
    double local = seconds >= 0.0 && seconds <= rocks::NumericLimits<double>::Max()
                       ? rocks::math::Fmod(seconds, length)
                       : 0.0;
    for (rocks::uint32 index = 0; index < SegmentCount; ++index) {
        const TourSegment segment = SegmentAt(index);
        if (local > segment.seconds && index + 1 < SegmentCount) {
            local -= segment.seconds;
            continue;
        }

        return PoseOnSegment(segment, local);
    }

    return OverviewPose();
}

double MaterialShowcaseTourIntroSeconds() noexcept {
    return IntroDollySeconds + IntroCraneSeconds;
}

MaterialShowcaseTourPose MaterialShowcaseTourIntroPoseAt(double seconds) noexcept {
    double local = seconds >= 0.0 && seconds <= rocks::NumericLimits<double>::Max() ? seconds : 0.0;
    for (rocks::uint32 index = 0; index < IntroSegmentCount; ++index) {
        const TourSegment segment = IntroSegmentAt(index);
        if (local > segment.seconds && index + 1 < IntroSegmentCount) {
            local -= segment.seconds;
            continue;
        }

        return PoseOnSegment(segment, local);
    }

    return OverviewPose();
}

} // namespace sandbox
