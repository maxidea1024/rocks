#pragma once

namespace breakwater {

// 카메라와 셔터의 유일한 시간축이다. 위치는 Rocks 월드 cm, 회전·수평 화각은 도 단위다.
// 불연속 탐색은 호출자가 view.cut으로 알려야 한다. 연속 재생에서는 노출 이력을 보존한다.
struct Shot {
    double forward;
    double right;
    double height;
    double pitch;
    double yaw;
    double fov;
};

inline constexpr double Duration = 90.0;
inline constexpr double Coast = 16.0;
inline constexpr double Threshold = 32.0;
inline constexpr double Hall = 57.0;
inline constexpr double OpenHall = 70.0;
inline constexpr double LeafTravel = 825.0;

// 매 프레임 속도를 누적하지 않는다. 검증 도중 임의의 시점으로 이동해도 같은 구도와 개방률을 얻는다.
Shot CameraAt(double seconds) noexcept;
double ApertureAt(double seconds) noexcept;

} // namespace breakwater
