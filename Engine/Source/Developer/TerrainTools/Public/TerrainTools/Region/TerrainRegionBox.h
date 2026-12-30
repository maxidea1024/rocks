#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 지형의 한 부분을 복사하고 붙이는 상자다(Docs/Design/Terrain 8.9.7절 — UE
// ALandscapeGizmoActiveActor의 자리). 레벨에 놓이는 Actor가 아니라 편집 도구가 가진 값이다.
//
// 사용 예:
//   TerrainRegionBox box;
//   box.location = Vec3d(1200.0, 800.0, 0.0);
//   box.yaw = 90.0;
//   box.size = Vec3d(-3200.0, 6400.0, 5000.0);   // 붙일 때 상자의 X로 뒤집는다
struct TerrainRegionBox {
    // 바닥의 가운데(World, cm)다.
    Vec3d location;
    // 지형의 Z를 축으로 지형에 대해 돈 각도(도)다.
    double yaw = 0.0;
    // World에서 잰 크기(cm)다. x나 y가 음수면 붙일 때 그 축으로 뒤집는다(크기는 절댓값이다). z는
    // 0보다 커야 한다.
    Vec3d size;

    friend constexpr bool operator==(const TerrainRegionBox&,
                                     const TerrainRegionBox&) noexcept = default;
};

} // namespace rocks
