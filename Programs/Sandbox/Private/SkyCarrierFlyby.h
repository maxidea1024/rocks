#pragma once

#include "SkyCarrierMotion.h"

#include <Base/Types.h>

namespace sandbox {

// 카메라 앞을 가로지르는 전투기다(Docs/Design/SkyCarrierDemo.ko.md "가로지르기"). 투어의 정해진
// 시각에 정해진 자리를 지나고, 그 밖의 시간에는 보이지 않는다. 기체 둘(wing 0·1)이 모든 장면을 나눠
// 맡는다.
inline constexpr rocks::uint32 SkyCarrierFlybyWings = 2;

// lapSeconds(투어 한 바퀴 안의 초, 한 바퀴를 넘으면 되풀이)에 wing번 기체가 날고 있으면 pose(origin
// 기준 월드 cm)를 채우고 참이다. 거짓이면 숨겨야 한다. 상태가 없어 같은 시각이면 같은 자세다.
bool SkyCarrierFlybyAt(const rocks::Vec3d& origin, rocks::uint32 wing, double lapSeconds,
                       SkyCarrierPose& pose) noexcept;

} // namespace sandbox
