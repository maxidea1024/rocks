#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <World/Debug/DebugText.h>
#include <World/Debug/LineBatcher.h>

// World 디버그 그리기 함수다(Docs/Design/Renderer 39.5d절 RS13d1 — UE DrawDebugHelpers.h).
// 이름·인자 순서·기본값·도형은 UE와 같다(UE FColor → Rocks Color, uint8 DepthPriority →
// DebugDepthGroup).
//
// - batcher 고르기(UE GetDebugLineBatcher): persistent거나 lifeTime > 0이면 지속, 아니면 일시
//   batcher이고 depthGroup이 Foreground면 Foreground 쪽이다. 수명은 persistent면 −1(영구), 아니면
//   lifeTime > 0이면 그 값, 아니면 batcher 기본(1초)이다. 일시 batcher의 선은 그린 프레임에만
//   그려진다.
// - World에 LineBatchSubsystem이 없거나 ROCKS_DEBUG_DRAWING이 0(Release 게임 빌드)이면 아무것도
//   그리지 않는다(UE는 빈 inline이고 Rocks는 함수 호출만 남는다).
// - 글자는 DrawDebugString이다(Docs/Design/EngineRuntime 45장). canvas·float history·spline은 아직
//   없다.
//
// 사용 예(게임 코드):
//   DrawDebugLine(world, start, end, Color::Red());                       // 이 프레임만
//   DrawDebugSphere(world, target, 50.0f, 12, Color::Green(), false, 3.0f); // 3초
//   DrawDebugBox(world, center, extent, Color::Blue(), true);             // 영구
//   FlushPersistentDebugLines(world);
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class World;

ROCKS_WORLD_API void FlushPersistentDebugLines(World& world) noexcept;

// 월드의 한 자리에 글자를 띄운다(Docs/Design/EngineRuntime 45장 — UE DrawDebugString). 그 자리가
// 글자의 왼쪽 위다. options 없이 부르면 흰색이고 FlushDebugStrings까지 남는다. text가 비면 같은
// Actor(없으면 Actor 없이 넣은 글자)의 글자를 모두 지운다. 매 프레임 부르는 코드는 duration을 0으로
// 준다. 잘못된 값이거나 상한을 넘거나 World에 DebugTextSubsystem이 없으면 넣지 않는다.
//
// 사용 예:
//   DrawDebugString(world, location, "Spawn point");
//   DrawDebugString(world, offset, "Stunned", {.baseActor = enemy, .duration = 2.0f});
ROCKS_WORLD_API void DrawDebugString(World& world, const Vec3d& location, StringView text) noexcept;
ROCKS_WORLD_API void DrawDebugString(World& world, const Vec3d& location, StringView text,
                                     const DebugTextOptions& options) noexcept;
// 글자를 모두 지운다(UE FlushDebugStrings).
ROCKS_WORLD_API void FlushDebugStrings(World& world) noexcept;

ROCKS_WORLD_API void DrawDebugLine(World& world, const Vec3d& start, const Vec3d& end, Color color,
                                   bool persistent = false, float lifeTime = -1.0f,
                                   DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                   float thickness = 0.0f) noexcept;

ROCKS_WORLD_API void DrawDebugPoint(World& world, const Vec3d& position, float size, Color color,
                                    bool persistent = false, float lifeTime = -1.0f,
                                    DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

// arrowSize가 0 이하면 10이다(UE).
ROCKS_WORLD_API void DrawDebugDirectionalArrow(World& world, const Vec3d& start, const Vec3d& end,
                                               float arrowSize, Color color,
                                               bool persistent = false, float lifeTime = -1.0f,
                                               DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                               float thickness = 0.0f) noexcept;

// center 중심·반 크기 extent 상자 모서리다.
ROCKS_WORLD_API void DrawDebugBox(World& world, const Vec3d& center, const Vec3d& extent,
                                  Color color, bool persistent = false, float lifeTime = -1.0f,
                                  DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                  float thickness = 0.0f) noexcept;
ROCKS_WORLD_API void DrawDebugBox(World& world, const Vec3d& center, const Vec3d& extent,
                                  const Quatd& rotation, Color color, bool persistent = false,
                                  float lifeTime = -1.0f,
                                  DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                  float thickness = 0.0f) noexcept;

// 축 셋(X 빨강·Y 초록·Z 파랑, 길이 scale)이다.
ROCKS_WORLD_API void DrawDebugCoordinateSystem(World& world, const Vec3d& location,
                                               const Rotator<double>& rotation, float scale,
                                               bool persistent = false, float lifeTime = -1.0f,
                                               DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                               float thickness = 0.0f) noexcept;

// 축 셋 방향 십자(길이 scale, 가운데 location)다.
ROCKS_WORLD_API void
DrawDebugCrosshairs(World& world, const Vec3d& location, const Rotator<double>& rotation,
                    float scale, Color color, bool persistent = false, float lifeTime = -1.0f,
                    DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

// transform의 Y·Z 축 평면 원(변 segments — 4 이상)이다. drawAxis면 Y·Z 지름 선도 그린다.
ROCKS_WORLD_API void DrawDebugCircle(World& world, const Mat4d& transform, double radius,
                                     int32 segments, Color color, bool persistent = false,
                                     float lifeTime = -1.0f,
                                     DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                     float thickness = 0.0f, bool drawAxis = true) noexcept;
ROCKS_WORLD_API void
DrawDebugCircle(World& world, const Vec3d& center, double radius, int32 segments, Color color,
                bool persistent = false, float lifeTime = -1.0f,
                DebugDepthGroup depthGroup = DebugDepthGroup::World, float thickness = 0.0f,
                const Vec3d& yAxis = Vec3d(0.0, 1.0, 0.0),
                const Vec3d& zAxis = Vec3d(0.0, 0.0, 1.0), bool drawAxis = true) noexcept;

// direction 둘레 ±angleWidth(라디안) 호다.
ROCKS_WORLD_API void DrawDebugCircleArc(World& world, const Vec3d& center, float radius,
                                        const Vec3d& direction, float angleWidth, int32 segments,
                                        Color color, bool persistent = false,
                                        float lifeTime = -1.0f,
                                        DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                        float thickness = 0.0f) noexcept;

ROCKS_WORLD_API void DrawDebugSphere(World& world, const Vec3d& center, float radius,
                                     int32 segments, Color color, bool persistent = false,
                                     float lifeTime = -1.0f,
                                     DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                     float thickness = 0.0f) noexcept;

ROCKS_WORLD_API void DrawDebugCylinder(World& world, const Vec3d& start, const Vec3d& end,
                                       float radius, int32 segments, Color color,
                                       bool persistent = false, float lifeTime = -1.0f,
                                       DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                       float thickness = 0.0f) noexcept;

// 반각 angleWidth·angleHeight(라디안) 원뿔이다.
ROCKS_WORLD_API void DrawDebugCone(World& world, const Vec3d& origin, const Vec3d& direction,
                                   float length, float angleWidth, float angleHeight,
                                   int32 numSides, Color color, bool persistent = false,
                                   float lifeTime = -1.0f,
                                   DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                   float thickness = 0.0f) noexcept;

ROCKS_WORLD_API void DrawDebugCapsule(World& world, const Vec3d& center, float halfHeight,
                                      float radius, const Quatd& rotation, Color color,
                                      bool persistent = false, float lifeTime = -1.0f,
                                      DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                      float thickness = 0.0f) noexcept;

// frustumToWorld(clip → world, 보통 view-projection 역행렬)로 펼친 절두체 모서리 12개다(근평면
// z = 1, 원평면 z = 0 — reversed Z).
ROCKS_WORLD_API void DrawDebugFrustum(World& world, const Mat4d& frustumToWorld, Color color,
                                      bool persistent = false, float lifeTime = -1.0f,
                                      DebugDepthGroup depthGroup = DebugDepthGroup::World,
                                      float thickness = 0.0f) noexcept;

// 카메라 모양(축, 상자, 렌즈 — UE 비율)이다.
ROCKS_WORLD_API void DrawDebugCamera(World& world, const Vec3d& location,
                                     const Rotator<double>& rotation, float fovDegrees,
                                     float scale = 1.0f, Color color = Color::White(),
                                     bool persistent = false, float lifeTime = -1.0f,
                                     DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

// 꽉 찬 상자(unlit 삼각형)다. UE처럼 depthGroup과 무관하게 World 쪽 batcher에 넣는다(그룹은 항목에
// 남는다).
ROCKS_WORLD_API void
DrawDebugSolidBox(World& world, const Box<double>& box, Color color,
                  const Transform& transform = Transform::Identity(), bool persistent = false,
                  float lifeTime = -1.0f,
                  DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;
ROCKS_WORLD_API void
DrawDebugSolidBox(World& world, const Vec3d& center, const Vec3d& extent, Color color,
                  bool persistent = false, float lifeTime = -1.0f,
                  DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;
ROCKS_WORLD_API void
DrawDebugSolidBox(World& world, const Vec3d& center, const Vec3d& extent, const Quatd& rotation,
                  Color color, bool persistent = false, float lifeTime = -1.0f,
                  DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

// 삼각형 목록 메시(unlit)다.
ROCKS_WORLD_API void DrawDebugMesh(World& world, Span<const Vec3d> vertices,
                                   Span<const int32> indices, Color color, bool persistent = false,
                                   float lifeTime = -1.0f,
                                   DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

// plane 위 location에 가장 가까운 점 둘레 사각형(반 크기 extents)과 법선 화살표다.
ROCKS_WORLD_API void
DrawDebugSolidPlane(World& world, const Plane<double>& plane, const Vec3d& location, float size,
                    Color color, bool persistent = false, float lifeTime = -1.0f,
                    DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;
ROCKS_WORLD_API void
DrawDebugSolidPlane(World& world, const Plane<double>& plane, const Vec3d& location,
                    const Vec2d& extents, Color color, bool persistent = false,
                    float lifeTime = -1.0f,
                    DebugDepthGroup depthGroup = DebugDepthGroup::World) noexcept;

} // namespace rocks
