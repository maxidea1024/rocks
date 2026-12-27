#pragma once

#include "SkyCarrierLayout.h"

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace sandbox {

// 포탑의 조준이다(Docs/Design/SkyCarrierDemo.ko.md "포탑"). 포탑들은 몇 초마다 새 표적을 받아 함께
// 돌아가고, 고른 뒤에는 표적을 따라 천천히 움직인다. 주포는 무겁게, 근접 방어 포탑은 빠르게 돈다.
// 항모 가까이 나는 기체가 있으면 그것을 겨눈다. 상태가 없어 같은 시각이면 같은 자세다.
struct SkyCarrierAim {
    // 포탑 몸통의 항모에 대한 회전이다.
    rocks::Quatd house;
    // 포신의 몸통에 대한 회전이다(포이 자리에서).
    rocks::Quatd guns;
};

// SkyCarrierTurrets의 index번 포탑이 seconds에 겨누는 자세다. visitor는 가까이 나는 기체의
// 항모 기준 위치(cm)이고 없으면 null이다.
SkyCarrierAim SkyCarrierAimAt(rocks::uint32 index, double seconds,
                              const rocks::Vec3d* visitor) noexcept;

} // namespace sandbox
