// sweep hit가 가리키는 면 고르기다(Docs/Design/PhysicsModule 4.5.1절 — UE FindMostOpposingFace·
// FindGeomOpposingNormal). 형상이 모서리나 꼭짓점에 닿으면 접촉점에 모인 면 가운데 sweep 방향에
// 가장 맞서는 면을 고른다. 장면 질의와 컴포넌트 대상 질의가 함께 쓴다.
#pragma once

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
// clang-format on

namespace JPH {

class Body;

} // namespace JPH

namespace rocks::physics {

// 시작 겹침이 아닌 sweep hit 하나다(Jolt 월드 값).
struct SweepContact {
    // body 루트에서 본 하위 형상 ID다.
    JPH::SubShapeID subShape;
    // 맞은 표면의 접촉점이다(m).
    JPH::RVec3 point = JPH::RVec3::sZero();
    // sweep의 단위 방향이다.
    JPH::Vec3 direction = JPH::Vec3::sZero();
    // 쓸고 간 형상 쪽 단위 법선이다. 구하지 못했으면 0이다(상자는 이 값이 있어야 면을 고른다).
    JPH::Vec3 normal = JPH::Vec3::sZero();
};

struct SweepFace {
    // 고른 삼각형의 하위 형상 ID다. 메시·heightfield가 아니면 맞은 것 그대로다.
    JPH::SubShapeID subShape;
    // 고른 면의 단위 바깥 법선이다. 뒷면도 맞는 원소는 sweep을 마주 보게 뒤집은 값이다.
    JPH::Vec3 normal = JPH::Vec3::sZero();
};

// 맞은 면을 고른다. 면이 없는 형상(구·캡슐·원기둥)이거나 고를 면이 없으면 거짓이고 face는 그대로다.
// body 잠금은 부르는 쪽이 잡는다.
bool FindSweepFace(const JPH::Body& body, const SweepContact& contact, SweepFace& face) noexcept;

// 하위 형상이 heightfield 삼각형이면 그 앞면(표면 밖)의 월드 단위 법선을 준다. 아니면 거짓이고
// normal은 그대로다. body 잠금은 부르는 쪽이 잡는다.
bool FindHeightfieldNormal(const JPH::Body& body, const JPH::SubShapeID& subShape,
                           JPH::Vec3& normal) noexcept;

} // namespace rocks::physics
