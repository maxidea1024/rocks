#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierMotion.h"

#include <Base/Types.h>

namespace sandbox {

// 링 코스다(Docs/Design/SkyCarrierDemo.ko.md "링 코스"). 투어의 마지막 구간에서 전투기가 하늘에
// 놓인 링을 차례로 지난다: 구름 위 급선회, 항모 배 밑, 수직 상승과 공중제비, 항모를 향한 급강하.
// 경로는 조절점의 B-spline이고 링은 그 경로 위에 있어 늘 한가운데를 지난다. 상태가 없어 같은
// 시각이면 같은 자세다. 이 게임 규칙 견본은 화면에 링 번호·시간·점수를 띄운다(SkyCarrierHud.h).
//
// 링은 배경음악의 박자에 놓인다: 지나는 순간이 마디의 첫 박이나 셋째 박이고, 링마다 곡의 화음에
// 맞는 음 하나를 울려 차례로 지나면 가락이 된다. 곡의 위치는 투어 시각이 정하므로(SkyCarrierTour.h)
// 코스가 시작할 때의 곡의 위치가 정해져 있어야 한다.
inline constexpr double SkyCarrierCourseSeconds = 40.0;
// 코스가 시작할 때의 곡의 위치(초)다. SkyCarrierTour.cpp의 장면 길이가 이 값을 지킨다.
inline constexpr double SkyCarrierCourseMusicStart = 162.0;
inline constexpr rocks::uint32 SkyCarrierCourseRings = 28;
// 곡의 한 박(초)이다(분당 166박, 넷이 한 마디).
inline constexpr double SkyCarrierBeatSeconds = 60.0 / 166.0;
// 마지막 링을 지난 전투기가 애프터버너를 켜고 튀어나가는 시각(초)이다. 곡의 137마디 첫 박이다.
inline constexpr double SkyCarrierBoostSeconds =
    137.0 * 4.0 * SkyCarrierBeatSeconds - SkyCarrierCourseMusicStart;

// SkyCarrierMotion이 받는 고리의 수다: 기다리는 고리들, 다음 고리, 조여드는 고리, 지난 고리가
// 둘씩(번갈아 쓴다).
inline constexpr rocks::uint32 SkyCarrierRingSlots = SkyCarrierCourseRings + 6;

// 0번이 카메라가 따르는 전투기, 1번이 앞서 나는 경쟁기다.
inline constexpr rocks::uint32 SkyCarrierCourseAircraft = 2;

// 링 하나다: origin 기준 월드 자세(고리 면이 회전의 +X를 본다), 안쪽 반지름(m)과 지나는
// 시각(초), 울리는 화음의 으뜸음과 가락의 음(레에서 잰 반음), 판정이다.
struct SkyCarrierRing {
    SkyCarrierPose pose;
    double radius = 0.0;
    double seconds = 0.0;
    float chord = 0.0f;
    float melody = 0.0f;
    // 참이면 PERFECT, 거짓이면 GREAT다. 조종을 받지 않는 연출이라 링마다 정해 둔다.
    bool perfect = true;
};

SkyCarrierRing SkyCarrierRingAt(const rocks::Vec3d& origin, rocks::uint32 index) noexcept;

// seconds까지 지난 링의 수다.
rocks::uint32 SkyCarrierRingsPassed(double seconds) noexcept;

// index번 링이 주는 점수다. 이어서 지난 링이 많을수록 크다.
rocks::uint32 SkyCarrierRingPoints(rocks::uint32 index) noexcept;

// 박자에 맞춰 뛰는 세기다: 박의 순간에 1이고 다음 박까지 0으로 잦아든다.
double SkyCarrierBeatPulse(double seconds) noexcept;

// 마지막으로 링을 지난 뒤의 시간(초)이다. 아직 지난 링이 없으면 음수다.
double SkyCarrierSinceRing(double seconds) noexcept;

// seconds에서 index번 기체의 자세다(origin 기준 월드 cm).
SkyCarrierPose SkyCarrierCoursePoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept;

// 0번 기체의 속력(cm/s)이다.
double SkyCarrierCourseSpeedAt(double seconds) noexcept;

// 도약하기 앞서 추력을 거두고 힘을 모으는 정도(0–1)다. 점화하면 0이다.
double SkyCarrierGatherAt(double seconds) noexcept;

// 애프터버너의 세기다: 점화 전에는 0, 켜지면 1.4 가까이 솟았다가 1로 가라앉는다.
double SkyCarrierBurnerAt(double seconds) noexcept;

// 뒤에서 쫓는 카메라다. 도약하는 순간 뒤로 밀려나 멈춰 서서 떠나는 기체를 배웅한다.
ShowcaseTourPose SkyCarrierCourseCameraAt(const rocks::Vec3d& origin, double seconds) noexcept;

} // namespace sandbox
