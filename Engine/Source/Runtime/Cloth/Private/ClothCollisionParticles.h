#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 하나의 충돌 입자 상태다(Docs/Design/ClothSimulation 11.3.1절 — UE 천 그룹의 충돌 입자 범위).
// 원소 i는 천 형상 목록(collisionShapes)의 i번째 형상이다.
namespace rocks {

struct ClothCollisionParticles {
    explicit ClothCollisionParticles(Allocator& allocator) noexcept
        : transforms(allocator), oldTransforms(allocator), lastSubframeTransforms(allocator),
          x(allocator), r(allocator), v(allocator), w(allocator) {
    }

    // 이번·지난 Update 자리의 solver 공간 형상 변환이다(UE CollisionTransforms·
    // OldCollisionTransforms — float TTransform, scale 포함).
    Array<Transform3f> transforms;
    Array<Transform3f> oldTransforms;
    // 마지막 substep 보간 앞의 위치·회전이다(UE LastSubframeCollisionTransformsCCD — CX5e가
    // 읽는다).
    Array<Transform3f> lastSubframeTransforms;
    // substep 보간 위치·회전과 선·각속도다(UE 충돌 입자 X·R·V·W).
    Array<Vec3> x;
    Array<Quat> r;
    Array<Vec3> v;
    Array<Vec3> w;
};

} // namespace rocks
