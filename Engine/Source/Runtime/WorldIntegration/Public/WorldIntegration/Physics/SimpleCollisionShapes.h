#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>

// 에셋의 단순 충돌(SimpleCollision)을 body 형상 원소로 바꾸는 함수다(Docs/Design/PhysicsModule
// 7.1.26절). 메시의 로드 사본과 쿠커가 같은 차례와 값의 원소를 얻는다. 원소는 collision
// 좌표계(메시나 뼈 공간 cm, scale 전)이고 충돌 켬과 질량 값을 옮긴다. 차례는 UE CreateGeometry와
// 같이 구, 상자, 캡슐, 테이퍼드 캡슐, 원기둥, convex다. 두 함수를 이 차례로 부른다.
//
// 사용 예:
//   Array<BodyShapeElement> elements(allocator);
//   (void)AppendPrimitiveCollisionShapes(mesh.simpleCollision, elements);
//   (void)AppendConvexCollisionShapes(mesh.simpleCollision, bakedPoints, elements);
namespace rocks {

// convex가 아닌 형상을 out 끝에 붙인다. 오류: 할당 실패(out은 그대로).
ROCKS_WORLDINTEGRATION_API Result<void>
AppendPrimitiveCollisionShapes(const SimpleCollision& collision,
                               Array<BodyShapeElement>& out) noexcept;

// convex를 out 끝에 붙인다. points는 convex마다 원소 transform을 구운 점이다(BakeConvexPoints).
// 오류: points 수가 convex 수와 다르거나 빈 포인터가 있음(InvalidArgument), 할당 실패. 실패하면
// out은 그대로다.
ROCKS_WORLDINTEGRATION_API Result<void>
AppendConvexCollisionShapes(const SimpleCollision& collision,
                            Span<const SharedPtr<ConvexHullPoints>> points,
                            Array<BodyShapeElement>& out) noexcept;

} // namespace rocks
