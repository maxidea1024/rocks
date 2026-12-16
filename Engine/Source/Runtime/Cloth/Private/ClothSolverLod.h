#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

#include "ClothAnimDriveConstraint.h"
#include "ClothAreaConstraints.h"
#include "ClothBackstopConstraint.h"
#include "ClothBendingElements.h"
#include "ClothCollisionSprings.h"
#include "ClothMaxDistanceConstraint.h"
#include "ClothSelfCollisionSpheres.h"
#include "ClothSelfIntersections.h"
#include "ClothVelocityField.h"
#include "ClothSpringConstraints.h"
#include "ClothTetherConstraints.h"

// solver 안 천 LOD 하나다(Docs/Design/ClothSimulation 9.2.1절 — UE FLODData). 입자 구간과 sim
// 삼각형 목록(9.2.2절), 구속(9.4절–9.6절), 속도장(9.7절·12.2절), 자기 충돌 구(12.3절),
// collision spring(12.4절), 엉킴 풀기(12.5절)를 가진다.
namespace rocks {

struct ClothSolverLod {
    explicit ClothSolverLod(Allocator& allocator) noexcept
        : triangles(allocator), edgeSprings(allocator), bendingSprings(allocator),
          bendingElements(allocator), areas(allocator), animDrive(allocator), tethers(allocator),
          velocityField(allocator), selfCollisionSpheres(allocator), collisionSprings(allocator),
          selfIntersections(allocator) {
    }

    // solver 입자 배열 안 첫 입자 번호와 입자 수(sim 정점 수)다.
    uint32 offset = 0;
    uint32 count = 0;
    // 역질량 0 입자 수다(질량을 정할 때 센다).
    uint32 kinematicCount = 0;
    // 같은 정점을 둘 이상 가진 삼각형을 지운 sim 삼각형 목록이다(LOD 안 정점 번호, 삼각형마다 셋).
    Array<uint32> triangles;
    // 9.4절–9.6절 구속이다(반복 순서: 가장자리 → 굽힘 spring → 굽힘 요소 → 면적 → 최대 거리 →
    // backstop → anim drive, tether는 init 마지막 — 9.3절).
    ClothSpringConstraints edgeSprings;
    ClothSpringConstraints bendingSprings;
    ClothBendingElements bendingElements;
    ClothAreaConstraints areas;
    ClothMaxDistanceConstraint maxDistance;
    ClothBackstopConstraint backstop;
    ClothAnimDriveConstraint animDrive;
    ClothTetherConstraints tethers;
    // 9.7절·12.2절 속도장(압력·공기역학)이다(구속이 아니라 적분의 힘 — 요소는 triangles 전체).
    ClothVelocityField velocityField;
    // 12.3절 자기 충돌 구다(init은 anim drive 뒤·tether 앞, 적용은 충돌 규칙 뒤).
    ClothSelfCollisionSpheres selfCollisionSpheres;
    // 12.4절 collision spring이다(init은 anim drive 뒤·구 init 앞, 적용은 충돌 규칙 뒤).
    ClothCollisionSprings collisionSprings;
    // 12.5절 엉킴 풀기다(교차 분석은 spring init 안, 적용은 구 init 뒤·tether 앞).
    ClothSelfIntersections selfIntersections;
};

} // namespace rocks
