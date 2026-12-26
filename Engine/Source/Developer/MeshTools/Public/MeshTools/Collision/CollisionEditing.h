#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>

// 단순 충돌 형상을 고치는 함수다(Docs/Design/MeshEditor 16.2절 5 — UE FStaticMeshEditor의 prim
// 함수들). 화면과 실행 취소를 모른다. 정적 메시 편집기가 EditFields 안에서 부른다.
namespace rocks {

// 형상 크기의 하한이다(cm — UE StaticMeshEditor MinPrimSize).
inline constexpr float CollisionShapeMinSize = 0.5f;

// 단순 충돌의 형상 하나를 가리킨다(UE FPrimData). index는 그 종류 배열의 번호다. 형상을 지우거나
// 실행 취소하면 다른 형상을 가리키거나 없는 번호가 될 수 있다(HasCollisionShape로 본다).
struct CollisionShapeRef {
    SimpleCollisionShapeKind kind = SimpleCollisionShapeKind::None;
    uint32 index = 0;

    friend constexpr bool operator==(const CollisionShapeRef&,
                                     const CollisionShapeRef&) noexcept = default;
};

// shape가 있는 형상을 가리키는지다.
ROCKS_MESHTOOLS_API bool HasCollisionShape(const SimpleCollision& collision,
                                           const CollisionShapeRef& shape) noexcept;

// 형상의 자세다(메시 공간 cm). 구는 회전이 없고, 크기는 convex만 1이 아닐 수 있다. 없는 형상이면 빈
// 값이다.
ROCKS_MESHTOOLS_API Optional<Transform>
CollisionShapeTransform(const SimpleCollision& collision, const CollisionShapeRef& shape) noexcept;

// 형상의 자세를 바꾼다. 구는 위치만, convex가 아닌 형상은 위치와 회전만 쓴다. 회전은 단위로
// 고친다. convex의 크기를 0으로 바꾸면 그 축은 1e-4로 남는다(충돌 자료가 0을 받지 않는다). 없는
// 형상이거나, 유한하지 않거나, 회전이 0이면 거짓이고 그대로다.
//
// 사용 예(옮기기):
//   Optional<Transform> pose = CollisionShapeTransform(collision, shape);
//   pose.Value().translation += drag;
//   SetCollisionShapeTransform(collision, shape, pose.Value());
ROCKS_MESHTOOLS_API bool SetCollisionShapeTransform(SimpleCollision& collision,
                                                    const CollisionShapeRef& shape,
                                                    const Transform& transform) noexcept;

// 형상의 크기를 바꾼다. scaleDelta는 배율이 바뀐 양이다(0.1 = 10% 키움).
// - convex: 크기에 scaleDelta를 더한다. 0이 되는 축은 1e-4로 남긴다.
// - 구: 절댓값이 가장 큰 축으로 반지름을, 상자는 축마다 두 배로 변을 키운다.
// - 캡슐: X·Y의 큰 쪽으로 반지름을, Z로 높이를 키운다. 반지름이 커진 만큼 길이가 준다.
// - 실린더: 캡슐과 같되 길이는 Z만 따른다. 테이퍼드 캡슐: X는 +Z 끝, Y는 −Z 끝 반지름이다.
// convex 말고는 scaleDelta에 meshRadius(메시 경계 구의 반지름, cm)를 곱한 만큼 자라고 하한은
// CollisionShapeMinSize다(캡슐과 테이퍼드 캡슐의 길이는 0까지). 없는 형상이거나 결과가 유한하지
// 않으면 거짓이고 그대로다.
ROCKS_MESHTOOLS_API bool ScaleCollisionShape(SimpleCollision& collision,
                                             const CollisionShapeRef& shape,
                                             const Vec3d& scaleDelta, double meshRadius) noexcept;

// saved에서 shape가 가리키는 형상을 collision의 같은 번호에 그대로 쓴다. 끌기의 걸음마다 시작할
// 때의 모양에서 다시 셈할 때 쓴다. 어느 한쪽에라도 없는 형상이면 거짓이고 그대로다.
//
// 사용 예:
//   RestoreCollisionShape(collision, atDragStart, shape);
//   ScaleCollisionShape(collision, shape, totalScaleDelta, radius);
ROCKS_MESHTOOLS_API bool RestoreCollisionShape(SimpleCollision& collision,
                                               const SimpleCollision& saved,
                                               const CollisionShapeRef& shape) noexcept;

// collision의 형상을 모두 out에 담는다(앞 내용은 버린다). convex는 같은 bulk를 가리킨다. 오류: 할당
// 실패 OutOfMemory(out은 빈다).
ROCKS_MESHTOOLS_API Result<void> CopySimpleCollision(const SimpleCollision& collision,
                                                     SimpleCollision& out) noexcept;

// 같은 종류에 자세가 같은(1e-4 안) 다른 형상이 있는지다(UE OverlapsExistingPrim — 크기는 보지
// 않는다).
ROCKS_MESHTOOLS_API bool OverlapsCollisionShape(const SimpleCollision& collision,
                                                const CollisionShapeRef& shape) noexcept;

// 겹치지 않을 때까지 형상을 step씩 옮긴다(새로 더한 형상 — UE OverlapNudge). 전체 형상 수만큼만
// 옮긴다. 없는 형상이거나, 아직 겹치거나(step이 0), 유한하지 않은 자리로 가면 거짓이다.
ROCKS_MESHTOOLS_API bool SeparateCollisionShape(SimpleCollision& collision,
                                                const CollisionShapeRef& shape,
                                                const Vec3d& step) noexcept;

// 형상을 덮는 축 정렬 상자다(메시 공간 cm). convexVertices는 convex 형상의 점이고 다른 종류는
// 쓰지 않는다. 없는 형상이거나 convex인데 점이 비었으면 빈 값이다.
ROCKS_MESHTOOLS_API Optional<Box<double>>
CollisionShapeBounds(const SimpleCollision& collision, const CollisionShapeRef& shape,
                     Span<const Vec3d> convexVertices) noexcept;

// shapes를 지우고 지운 수를 돌려준다. 없는 형상과 겹친 참조는 무시한다. 뒤 형상의 번호가 당겨진다.
ROCKS_MESHTOOLS_API usize DeleteCollisionShapes(SimpleCollision& collision,
                                                Span<const CollisionShapeRef> shapes) noexcept;

// shapes를 배열 끝에 복제해 offset만큼 옮기고, shapes가 새 형상을 가리키게 한다. convex는 같은
// bulk를 가리킨다.
//
// 오류: 없는 형상이 있으면 InvalidArgument, 형상 수가 CollisionMaxElements를 넘으면
// CapacityExceeded, 할당 실패 OutOfMemory. 실패하면 collision과 shapes는 그대로다.
ROCKS_MESHTOOLS_API Result<void> DuplicateCollisionShapes(SimpleCollision& collision,
                                                          Span<CollisionShapeRef> shapes,
                                                          const Vec3d& offset) noexcept;

// box와 같은 convex를 만든다(UE ConvexFromBoxElem). 꼭짓점 여덟과 삼각형 열둘은 geometry에(앞
// 내용은 버린다), 자세·이름·충돌 설정은 convex에 쓴다. convex의 bulk는 그대로이므로 부르는 쪽이
// geometry를 저장해 채운다. 오류: 할당 실패 OutOfMemory(geometry는 빈다).
ROCKS_MESHTOOLS_API Result<void> MakeBoxConvex(const CollisionBox& box, ConvexGeometry& geometry,
                                               CollisionConvex& convex) noexcept;

} // namespace rocks
