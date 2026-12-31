#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 메시와 스켈레톤 viewport가 그리는 도형의 선이다(Docs/Design/MeshEditor 16.6절 3 — UE
// PrimitiveDrawingUtils· PhysDrawing). 모두 out 뒤에 더한다. 오류는 할당 실패뿐이고, 그때까지 더한
// 것은 남는다.
namespace rocks::editor {

// 선 하나다(cm).
struct MeshWireLine {
    Vec3d start{};
    Vec3d end{};
};

// 원의 각 수다(UE DrawCollisionSides).
inline constexpr uint32 MeshWireCircleSides = 32;
// 소켓 마름모의 크기다(cm — 꼭짓점까지의 거리).
inline constexpr double MeshWireSocketSize = 5.0;
// 소켓 마름모의 선 수다.
inline constexpr usize MeshWireSocketLines = 12;

// center에서 x 방향이 0이고 y 쪽으로 from에서 to까지(라디안) 도는 호다. x와 y는 서로 수직인 단위
// 벡터다. sides는 0이 아니다.
ROCKS_SKELETONVIEW_API Result<void> AppendArcWire(const Vec3d& center, const Vec3d& x,
                                                  const Vec3d& y, double from, double to,
                                                  double radius, uint32 sides,
                                                  Array<MeshWireLine>& out) noexcept;
// center를 지나고 x·y 평면에 놓인 원이다. x와 y는 서로 수직인 단위 벡터다. sides는 0이 아니다.
ROCKS_SKELETONVIEW_API Result<void> AppendCircleWire(const Vec3d& center, const Vec3d& x,
                                                     const Vec3d& y, double radius,
                                                     Array<MeshWireLine>& out,
                                                     uint32 sides = MeshWireCircleSides) noexcept;
// box의 열두 모서리다. pose로 옮긴다.
ROCKS_SKELETONVIEW_API Result<void> AppendBoxWire(const Box<double>& box, const Transform& pose,
                                                  Array<MeshWireLine>& out) noexcept;
// 소켓 자리의 마름모다. size는 꼭짓점까지의 거리(cm)이고 소켓의 크기도 곱한다.
ROCKS_SKELETONVIEW_API Result<void> AppendSocketWire(const Transform& socket,
                                                     Array<MeshWireLine>& out,
                                                     double size = MeshWireSocketSize) noexcept;

} // namespace rocks::editor
