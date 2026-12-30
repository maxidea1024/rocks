#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 새 spline component가 붙을 자리다(Docs/Design/Terrain 8.12.2절 — UE
// ALandscapeProxy::CreateSplineComponent). 지형 주인의 root에 붙고 root의 scale을 상쇄해, 폭과
// 감쇠가 cm가 된다.
struct TerrainSplineComponentPlacement {
    ObjectHandle root;
    // root에서 본 자리다.
    Transform relative = Transform::Identity();
    // 그 자리의 spline 좌표 → World다.
    Mat4d componentToWorld = Mat4d::Identity();

    // 지형 주인 terrain의 자리를 구한다. 오류: root가 없음, root의 scale이 0이거나 유한하지 않음
    // InvalidArgument, 빌리기의 오류.
    static Result<TerrainSplineComponentPlacement> Find(World& world,
                                                        ObjectHandle terrain) noexcept;

    // 다른 지형의 spline component와 World에서 같은 자리를 구한다(UE KeepWorldTransform). root의
    // 축에서 비켜 돌린 component면 비균일 scale의 shear를 버린다. 오류는 Find와 같다.
    static Result<TerrainSplineComponentPlacement> FindLike(World& world, ObjectHandle terrain,
                                                            ObjectHandle component) noexcept;
};

} // namespace rocks
