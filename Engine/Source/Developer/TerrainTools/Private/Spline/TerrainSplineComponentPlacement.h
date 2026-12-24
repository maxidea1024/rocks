#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 새 spline component가 붙을 자리다(Docs/Design/Terrain 8.12.2절 — UE
// ALandscapeProxy::CreateSplineComponent). 지형 주인의 root에 붙고 root의 scale을 상쇄해, 폭과
// 감쇠가 cm가 된다.
struct TerrainSplineComponentPlacement {
    ObjectHandle root;
    Vec3d relativeScale = Vec3d::One();
    // 그 자리의 spline 좌표 → World다.
    Mat4d componentToWorld = Mat4d::Identity();

    // 지형 주인 terrain의 자리를 구한다. 오류: root가 없음, root의 scale이 0이거나 유한하지 않음
    // InvalidArgument, 빌리기의 오류.
    static Result<TerrainSplineComponentPlacement> Find(World& world,
                                                        ObjectHandle terrain) noexcept;
};

} // namespace rocks
