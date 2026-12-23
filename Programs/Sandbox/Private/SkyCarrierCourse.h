#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierMotion.h"

#include <Base/Types.h>

namespace sandbox {

// 링 코스다(Docs/Design/SkyCarrierDemo.ko.md "링 코스"). 투어의 마지막 구간에서 전투기가 하늘에
// 놓인 링을 차례로 지난다: 구름 위 급선회, 항모 배 밑, 수직 상승과 공중제비, 항모를 향한 급강하.
// 경로는 조절점의 B-spline이고 링은 그 경로 위에 있어 늘 한가운데를 지난다. 상태가 없어 같은
// 시각이면 같은 자세다. 이 게임 규칙 견본은 화면에 링 번호·시간·점수를 띄운다(SkyCarrierHud.h).
inline constexpr double SkyCarrierCourseSeconds = 40.0;
inline constexpr rocks::uint32 SkyCarrierCourseRings = 10;
// 링 하나의 점수다.
inline constexpr rocks::uint32 SkyCarrierRingScore = 500;

// 0번이 카메라가 따르는 전투기, 1번이 앞서 나는 경쟁기다.
inline constexpr rocks::uint32 SkyCarrierCourseAircraft = 2;

// 링 하나다: origin 기준 월드 자세(고리 면이 회전의 +X를 본다), 안쪽 반지름(m)과 지나는
// 시각(초)이다.
struct SkyCarrierRing {
    SkyCarrierPose pose;
    double radius = 0.0;
    double seconds = 0.0;
};

SkyCarrierRing SkyCarrierRingAt(const rocks::Vec3d& origin, rocks::uint32 index) noexcept;

// seconds까지 지난 링의 수다.
rocks::uint32 SkyCarrierRingsPassed(double seconds) noexcept;

// 마지막으로 링을 지난 뒤의 시간(초)이다. 아직 지난 링이 없으면 음수다.
double SkyCarrierSinceRing(double seconds) noexcept;

// seconds에서 index번 기체의 자세다(origin 기준 월드 cm).
SkyCarrierPose SkyCarrierCoursePoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept;

// 0번 기체의 속력(cm/s)이다.
double SkyCarrierCourseSpeedAt(double seconds) noexcept;

// 뒤에서 쫓는 카메라다. 끝에서는 멈춰 서서 떠나는 기체를 배웅한다.
ShowcaseTourPose SkyCarrierCourseCameraAt(const rocks::Vec3d& origin, double seconds) noexcept;

} // namespace sandbox
