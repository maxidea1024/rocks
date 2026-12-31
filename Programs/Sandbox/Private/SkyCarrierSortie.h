#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierMotion.h"

#include <Base/Types.h>

namespace sandbox {

// 출격이다(Docs/Design/SkyCarrierDemo.ko.md "출격"). 투어 마지막의 다섯 구간을 난다.
// 경로는 조절점의 3차 B-spline이라 위치·속도·가속이 이어진다. 상태가 없어 같은 시각이면
// 같은 자세다.
enum class SkyCarrierSortieLeg : rocks::uint8 {
    // 갑판에서 뒷문을 닫고 날개를 편 뒤 떠올라, 바퀴를 접고 함수 사이로 나가 구름으로 뛰어든다
    // (순서는 SkyCarrierLaunchControls). 카메라는 밖에서 따라간다.
    Launch,
    // 구름 아래로 내려가 산과 호수 사이를 활공한다(SkyCarrierGlide.h). 카메라는 컷마다 자리가
    // 다르다.
    Glide,
    // 구름을 뚫고 나와 항모 위를 지난다. 카메라는 왼쪽 조종사의 눈이다.
    Return,
    // 전투기가 등 켜진 터널 셋을 지난다(SkyCarrierTunnel.h).
    Tunnel,
    // 전투기가 하늘에 놓인 링을 차례로 지난다(SkyCarrierCourse.h).
    Course
};

inline constexpr double SkyCarrierLaunchSeconds = 30.0;
inline constexpr double SkyCarrierReturnSeconds = 22.0;

// 0번이 강습기, 1·2번이 돌아오는 구간에서 앞서 날고 터널과 링 코스를 도는 전투기다.
inline constexpr rocks::uint32 SkyCarrierSortieAircraft = 3;

// leg의 시작에서 seconds 뒤에 index번 기체가 날고 있으면 pose(월드 cm)를 채우고 참이다. 경로는
// origin(항모 자리)을 따라 옮겨 가고, 땅 위를 나는 활공만 옮기지 않는다. 거짓이면 숨겨야 한다.
bool SkyCarrierSortieAt(const rocks::Vec3d& origin, rocks::uint32 index, SkyCarrierSortieLeg leg,
                        double seconds, SkyCarrierPose& pose) noexcept;

// leg의 시작에서 seconds 뒤의 카메라 자세다.
ShowcaseTourPose SkyCarrierSortieCameraAt(const rocks::Vec3d& origin, SkyCarrierSortieLeg leg,
                                          double seconds) noexcept;

} // namespace sandbox
