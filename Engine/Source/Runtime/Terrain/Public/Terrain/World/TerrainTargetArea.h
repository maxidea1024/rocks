#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// render target에 그릴 지형의 범위다(Docs/Design/Terrain 17.9.3절). toWorld의 xy 평면에 놓인
// 사각형이고, 대상의 왼쪽 위 모서리가 minimum, 오른쪽 아래 모서리가 maximum이다. 회전해도 된다.
// 지형의 로컬 위쪽 축을 따라 지형에 내린다. 기본값(minimum과 maximum이 같다)은 로드된 지형
// 전체다.
//
// 사용 예(주인공 둘레 100 m):
//   TerrainTargetArea area;
//   area.toWorld.translation = playerLocation;
//   area.minimum = Vec2d(-5000.0, -5000.0);
//   area.maximum = Vec2d(5000.0, 5000.0);
//   (void)terrains->RenderHeightmap(terrainGuid, target, area);
struct TerrainTargetArea {
    Transform toWorld = Transform::Identity();
    Vec2d minimum{};
    Vec2d maximum{};

    // 로드된 지형 전체를 뜻하는지다.
    bool IsWholeTerrain() const noexcept {
        return minimum == maximum;
    }
};

} // namespace rocks
