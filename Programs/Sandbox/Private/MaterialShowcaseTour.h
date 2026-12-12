#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace sandbox {

// 자동 투어의 설계 수치다(Docs/Design/MaterialSystem 20.12절). 단위 cm·초·도. 경로와 경로 시험이
// 같이 쓴다.
namespace showcase_tour {

// 카메라가 넘지 않는 속도(초당 cm)다. smootherstep 최고 속도는 평균의 1.875배라 구간 길이를 이
// 아래로 맞춘다.
inline constexpr double MaxSpeed = 400.0;
// 구체 겉면에서 카메라가 떨어져야 할 여유(cm)다(구체 반지름에 더한다).
inline constexpr double SphereClearance = 80.0;
// 줄을 지날 때 카메라가 줄 앞으로 떨어진 거리와 구체 중심 위 높이다.
inline constexpr double RowViewDistance = 420.0;
inline constexpr double RowViewHeight = 180.0;
// 줄 지나감이 양 끝 칸 Y에서 안쪽으로 들어와 시작·끝나는 거리다(끝 칸이 화면 가장자리가 아니라
// 가운데 쪽에 보인다 — 반 칸).
inline constexpr double RowPassInset = 85.0;
// 전경과 줄 지나감의 수평 시야(도)다. 줄 앞은 좁혀 구체가 화면 가장자리에서 늘어나지 않게 한다.
inline constexpr double OverviewFieldOfView = 90.0;
inline constexpr double RowFieldOfView = 55.0;
// 도입(20.14·20.20절): 시작점이 터널 출구에서 들어간 거리, 터널 안 카메라 높이, 터널 안 수평
// 시야다.
inline constexpr double IntroStartDepth = 900.0;
inline constexpr double IntroHeight = 200.0;
inline constexpr double IntroFieldOfView = 70.0;
// 터널 안에서 벽·천장·바닥과 떨어져야 할 거리(cm)다(경로 시험).
inline constexpr double TunnelClearance = 100.0;

} // namespace showcase_tour

// 자동 투어의 한 시점 카메라 자세다(위치 cm, 회전 도 — UE 좌표, 수평 시야 도).
struct MaterialShowcaseTourPose {
    rocks::Vec3d location;
    rocks::Rotator<double> rotation;
    double fieldOfView = showcase_tour::OverviewFieldOfView;
};

// 투어 한 바퀴의 길이(초)다(20.12·20.20절 — 8줄 × 16칸이면 160초).
double MaterialShowcaseTourSeconds() noexcept;

// 터널 도입의 길이(초)다(20.14·20.20절 — 11초).
double MaterialShowcaseTourIntroSeconds() noexcept;

// 터널 도입 시작에서 seconds 뒤의 카메라 자세다(20.14·20.20절). 터널 안에서 출구로 나아가고(5초),
// 출구에서 전경 자세로 올라간다(6초 — 전경 머묾은 되풀이의 첫 구간이 맡는다). [0, 도입 길이] 밖은 양 끝 자세다(비유한
// 값은 0초로 본다). 끝 자세는 MaterialShowcaseTourPoseAt(0)과 같아 되풀이가 이음매 없이 이어진다.
//
// 사용 예:
//   const MaterialShowcaseTourPose pose = MaterialShowcaseTourIntroPoseAt(introElapsed);
MaterialShowcaseTourPose MaterialShowcaseTourIntroPoseAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤의 카메라 자세다. 한 바퀴를 넘으면 되풀이한다(음수·비유한 값은 0초로
// 본다). 전경 → 줄마다 전시물 앞을 옆으로 지남(뱀 모양) → 전경이고, 핵심 자세 사이를
// smootherstep으로 잇는다(위치·회전·시야 — 20.12절).
//
// 사용 예:
//   const MaterialShowcaseTourPose pose = MaterialShowcaseTourPoseAt(elapsed);
//   root.SetRelativeLocation(pose.location);
MaterialShowcaseTourPose MaterialShowcaseTourPoseAt(double seconds) noexcept;

} // namespace sandbox
