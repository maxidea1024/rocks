#pragma once

#include <Core/Result.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {
class SplineComponent;
}

namespace sandbox {

// 롤러코스터 탑승 카메라의 설계 수치다(Docs/Design/MaterialSystem 20.24절). 단위 cm·초·도. 탑승
// 경로와 경로 시험이 같이 쓴다.
namespace showcase_tour {

// 카메라가 넘지 않는 속도(초당 cm — 경로 시험 한계: 0.05초에 20 cm)와 레일의 순항 속도다. 카메라는
// 레일 위 SeatHeight라 언덕 꼭대기·기울인 반원에서 레일보다 빨리 움직인다(약 1.09배 — 380이면 한계를
// 넘었다, 20.24절).
inline constexpr double MaxSpeed = 400.0;
inline constexpr double CruiseSpeed = 360.0;
static_assert(CruiseSpeed <= MaxSpeed, "the coaster cruises below the tested speed limit");
// 역 정차 시간(초)이다.
inline constexpr double StationDwellSeconds = 2.0;
// 레일 윗면에서 카메라까지 높이(궤도 up 방향)와 수평 시야(도)다.
inline constexpr double SeatHeight = 140.0;
inline constexpr double FieldOfView = 80.0;
// 전시물이 바라보는 탑승 자리가 궤도에서 앞선(아직 오는 쪽) 거리다(20.24절 — 다가오는 열차를 본다.
// 바로 보기 카메라도 이 자리다).
inline constexpr double ExhibitFacingLead = 700.0;
// 경로 시험: 표본 간격(초), 구체 겉면에서 떨어져야 할 여유(구체 반지름에 더한다), 전시물을
// 지났다고 볼 구체 중심 거리, 한 바퀴 이음매 허용(cm).
inline constexpr double SampleSeconds = 0.05;
inline constexpr double SphereClearance = 80.0;
inline constexpr double PassReach = 400.0;
inline constexpr double SeamTolerance = 1.0;

} // namespace showcase_tour

// 탑승 카메라의 한 시점 자세다(위치 cm, 회전 도 — UE 좌표, 수평 시야 도).
struct MaterialShowcaseTourPose {
    rocks::Vec3d location;
    rocks::Rotator<double> rotation;
    double fieldOfView = showcase_tour::FieldOfView;
};

// 한 바퀴의 속도 계획이다(궤도 거리 cm — 0이 역 정차점). 정차 → launchEnd(터널 출구)까지
// smootherstep 가속 → 순항 → brakeStart(터널 안쪽 끝)부터 length(다시 정차점)까지 감속이다.
struct MaterialShowcaseRide {
    double length = 0.0;
    double launchEnd = 0.0;
    double brakeStart = 0.0;
};

// 정차점에서 터널 출구까지 가속하는 시간(초)이다(평균 속도는 순항의 반).
double MaterialShowcaseRideLaunchSeconds(const MaterialShowcaseRide& ride) noexcept;

// 한 바퀴(정차 → 가속 → 순항 → 감속)의 길이(초)다.
double MaterialShowcaseRideLapSeconds(const MaterialShowcaseRide& ride) noexcept;

// 탑승 시작(정차 시작)에서 seconds 뒤의 궤도 거리(cm)다. 한 바퀴를 넘으면 되풀이한다(음수·비유한
// 값은 0초로 본다).
//
// 사용 예:
//   const double distance = MaterialShowcaseRideDistanceAt(ride, tourSeconds);
double MaterialShowcaseRideDistanceAt(const MaterialShowcaseRide& ride, double seconds) noexcept;

// 궤도 거리 distance의 카메라 자세다: 레일 + SeatHeight(궤도 up 방향)에서 진행 방향(기울임 roll
// 포함)을 본다. 오류: 궤도 회전을 Rotator로 바꿀 수 없음(InvalidArgument — 단위 quaternion이
// 아님).
rocks::Result<MaterialShowcaseTourPose>
MaterialShowcaseRidePoseAt(const rocks::SplineComponent& track, double distance) noexcept;

} // namespace sandbox
