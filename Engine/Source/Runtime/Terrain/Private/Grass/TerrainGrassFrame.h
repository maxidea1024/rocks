#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// Tick 한 번에서 지형 하나의 값이다. grass의 거리 계산은 모두 지형 공간(지형의 회전과 이동만
// 있고 scale은 1)에서 한다.
struct TerrainGrassFrame {
    Guid terrain{};
    // 지형 공간 → world다. scale은 1이다.
    Transform toWorld;
    // 지형 정점 좌표에 곱하는 지형의 scale이다.
    Vec3d scale = Vec3d::One();
    // 지형 공간의 카메라들이다.
    Array<Vec3d> views{TerrainAllocator()};
    // 지형 공간의 쥔 자리들이다(TerrainGrassHold). 카메라와 섞지 않는다.
    Array<Vec3d> holdViews{TerrainAllocator()};
    // 지형 root가 Movable이다. grass도 Movable이라야 게임 중에 따라 움직인다.
    bool movable = false;
    // 거짓이면 이 지형의 grass를 모두 지운다.
    bool enabled = false;
};

} // namespace rocks
