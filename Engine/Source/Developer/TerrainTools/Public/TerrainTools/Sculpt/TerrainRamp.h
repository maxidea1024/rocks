#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector3.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>

namespace rocks {

// 두 점을 잇는 경사로다(Docs/Design/Terrain 8.9.5절 — UE FLandscapeToolRamp). 가운데는 두 점을 잇는
// 직선의 높이가 되고, 옆은 감쇠만큼 지금 높이로 부드럽게 이어진다. World를 모르므로 에디터, 명령줄,
// 시험이 같은 식을 쓴다.
//
// 사용 예(정점 (10, 10)에서 (40, 10)까지, 로컬 높이 0에서 50까지, 폭 여덟 정점):
//   TerrainRamp ramp;
//   ramp.start = Vec3d(10.0, 10.0, 0.0);
//   ramp.end = Vec3d(40.0, 10.0, 50.0);
//   ramp.halfWidth = 4.0;
//   ramp.Apply(grid);
struct ROCKS_TERRAINTOOLS_API TerrainRamp {
    // 두 끝이다. x와 y는 정점 좌표, z는 지형의 로컬 높이(TerrainHeightCodec::ToLocalHeight)다.
    Vec3d start{0.0, 0.0, 0.0};
    Vec3d end{0.0, 0.0, 0.0};
    // 가운데 선에서 가장자리까지의 거리(정점)다.
    double halfWidth = 1.0;
    // 폭 가운데 옆으로 이어지는 부분의 비율이다(0–1).
    double sideFalloff = 0.4;

    // 값이 유한하고, halfWidth가 0보다 크고, sideFalloff가 0–1인지다.
    bool IsValid() const noexcept;

    // 두 점의 XY가 달라 방향이 있는지다. 없으면 바꾸는 정점도 없다.
    bool HasDirection() const noexcept;

    // 경사로가 바꿀 수 있는 정점의 사각형을 extent(둘 다 max는 들지 않는다)로 자른 것이다. 겹치지
    // 않거나 방향이 없으면 비어 있다. IsValid여야 한다(계약).
    IntRect Bounds(const IntRect& extent) const noexcept;

    // grid 안의 정점을 경사로의 높이로 바꾼다. 올리기도 하고 내리기도 한다. IsValid여야 한다(계약).
    void Apply(TerrainHeightGrid& grid) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
