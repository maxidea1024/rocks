#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>

// 메시 점에 단순 충돌 형상을 맞추는 함수다(Docs/Design/MeshEditor 16.2절 — UE GeomFitUtils). 결과는
// 입력만으로 정해진다.
namespace rocks {

// 맞출 점이다. 위치마다 scale(정적 메시 빌드 배율)을 곱한 점에 맞춘다.
struct CollisionFitPoints {
    // LOD 0 원본의 정점 위치다(MeshSource::Positions).
    Span<const Vec3> positions;
    Vec3d scale = Vec3d(1.0, 1.0, 1.0);
};

// k-DOP의 평면 방향 묶음이다(UE KDopDir10X·10Y·10Z·18·26). 10DOP은 이름의 축과 나란한 모서리를
// 깎는다.
enum class CollisionKDop : uint8 {
    TenX,
    TenY,
    TenZ,
    Eighteen,
    TwentySix
};

// 점들을 덮는 축 정렬 상자를 out의 center·rotation·size에 쓴다(다른 필드는 그대로). 두께가 거의
// 0인 축은 2e-4 cm로 올린다. 점이 없거나 유한하지 않으면 거짓이고 out은 그대로다.
//
// 사용 예:
//   CollisionBox box;
//   if (FitCollisionBox({.positions = source.Positions(), .scale = build.buildScale}, box)) {
//       collision.boxes.TryPushBack(box);
//   }
ROCKS_MESHTOOLS_API bool FitCollisionBox(const CollisionFitPoints& points,
                                         CollisionBox& out) noexcept;

// 점들을 덮는 작은 구를 out의 center·radius에 쓴다. 두 방법(Ritter, 상자 중심)으로 구해 작은 것을
// 고른다. 점이 없거나 유한하지 않거나 반지름이 0이면 거짓이고 out은 그대로다.
ROCKS_MESHTOOLS_API bool FitCollisionSphere(const CollisionFitPoints& points,
                                            CollisionSphere& out) noexcept;

// 점들에 맞춘 캡슐을 out의 center·rotation·radius·length에 쓴다. 축은 상자의 가장 긴 변과
// 나란하다(같으면 X, Y, Z 순). length는 0일 수 있다. UE와 같이 중심을 옮기지 않고 반지름을 절반씩만
// 넓히므로 모서리의 점이 조금 밖에 남을 수 있다. 거짓인 경우는 구와 같다.
ROCKS_MESHTOOLS_API bool FitCollisionCapsule(const CollisionFitPoints& points,
                                             CollisionCapsule& out) noexcept;

// 점들을 덮는 k-DOP을 out에 채운다(점과 삼각형 — 앞 내용은 버린다). 평면은 점에서 0.1 cm 밖이다.
// 점이 없거나 유한하지 않거나 부피가 없으면 거짓이고 out은 빈다. 오류: 할당 실패 OutOfMemory(out은
// 빈다).
ROCKS_MESHTOOLS_API Result<bool> FitCollisionKDop(const CollisionFitPoints& points,
                                                  CollisionKDop directions,
                                                  ConvexGeometry& out) noexcept;

} // namespace rocks
