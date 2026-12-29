// 형상 질의가 시작한 자리(time 0)에서 닿은 면이 형상을 밀어낼 방향과, 삼각형이 면으로 닿았는지
// 변으로 닿았는지다(Docs/Design/PhysicsModule 4.5.3절). Jolt가 돌려준 축을 그대로 쓰면 틀리는
// 경우를 바로잡는다. 대상 자세는 부르는 쪽이 body 잠금 안에서 복사해 준다.
#pragma once

#include <Collision/CollisionShape.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
// clang-format on

namespace JPH {

class Shape;
class TransformedShape;

} // namespace JPH

namespace rocks::physics {

// 질의 형상과 시작 자세다(Jolt 월드 값). line 질의는 kind만 쓴다.
struct SweptShape {
    CollisionShapeKind kind = CollisionShapeKind::Line;
    const JPH::Shape* shape = nullptr;
    // 질량 중심의 시작 자세다.
    JPH::RMat44 start = JPH::RMat44::sIdentity();
};

// subShape가 heightfield 삼각형이면 그 앞면(표면 밖)의 월드 단위 법선을 준다. 아니면 거짓이고
// normal은 그대로다.
bool FindHeightfieldNormal(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                           JPH::Vec3& normal) noexcept;

// 형상의 중심이 삼각형 평면 위라 어느 쪽으로 밀어도 깊이가 같으면 앞면의 월드 단위 법선을 준다.
// normal은 들어올 때 지금의 밀어낼 방향(모르면 0)이고, 거짓이면 그대로다. contact는 대상 표면의
// 접촉점이다.
bool FindCenteredNormal(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                        const SweptShape& swept, JPH::RVec3Arg contact, JPH::Vec3& normal) noexcept;

// subShape가 메시·heightfield의 삼각형인지다.
bool IsTriangle(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape) noexcept;

// 삼각형이 자기 면으로 닿았는지다(밀어낼 방향이 면 법선과 나란하다). 아니면 변이나 꼭짓점으로 닿은
// 것이다.
bool IsFaceContact(const JPH::TransformedShape& target, const JPH::SubShapeID& subShape,
                   JPH::Vec3Arg normal) noexcept;

// 삼각형 next가 contact에서 삼각형 face를 이어 가는지다: 꺾인 각이 5도보다 작거나, face의 평면을
// 넘지 않거나, contact에서 face에 닿은 형상 쪽으로 솟지 않는다(내리막). faceNormal은 face가 형상을
// 밀어낼 단위 방향이고, face가 변으로 닿아 모르면 0이다(꺾인 각만 본다). 벽이나 오르막은 거짓이다.
bool ContinuesFace(const JPH::TransformedShape& target, const JPH::SubShapeID& face,
                   JPH::Vec3Arg faceNormal, const JPH::SubShapeID& next,
                   JPH::RVec3Arg contact) noexcept;

// 삼각형 next가 삼각형 face와 5도보다 작게 꺾이고, 단위 방향 up으로 face의 가장 높은 꼭짓점을 넘지
// 않는지다. face를 무시해도 되면 next도 그렇다.
bool ExtendsFace(const JPH::TransformedShape& target, const JPH::SubShapeID& face, JPH::Vec3Arg up,
                 const JPH::SubShapeID& next, JPH::RVec3Arg contact) noexcept;

} // namespace rocks::physics
