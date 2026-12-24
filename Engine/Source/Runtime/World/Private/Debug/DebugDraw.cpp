#include <World/Debug/DebugDraw.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Math/VectorUtility.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

// World 디버그 그리기 함수다(Docs/Design/Renderer 39.5d절 RS13d1 — UE DrawDebugHelpers.cpp의 식).
namespace rocks {

namespace {

// 원·호의 최소 변 수다(UE).
constexpr int32 DebugDrawMinCircleSegments = 4;
// arrowSize가 0 이하일 때 쓰는 촉 크기다(UE).
constexpr float DebugDrawDefaultArrowSize = 10.0f;
// 십자 반 길이 배율이다(UE 0.5 × 축).
constexpr double DebugDrawCrosshairHalf = 0.5;
// 카메라 모양 기준 크기·비율이다(UE BaseScale·BaseProportions).
constexpr double DebugDrawCameraBaseScale = 4.0;
const Vec3d DebugDrawCameraProportions(2.0, 1.0, 1.5);
// 평면 법선 화살표 길이·촉 크기다(UE).
constexpr double DebugDrawPlaneArrowLength = 16.0;
constexpr float DebugDrawPlaneArrowSize = 8.0f;
// 절두체 모서리 수와 상자 꼭짓점 축 수다.
constexpr uint32 DebugDrawFrustumAxisCorners = 2;

// UE GetDebugLineBatcher다(ROCKS_DEBUG_DRAWING이 0이거나 Subsystem이 없으면 null).
LineBatcher* DebugDrawBatcher(World& world, bool persistent, float lifeTime,
                              bool foreground) noexcept {
#if ROCKS_DEBUG_DRAWING
    LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>();
    if (lines == nullptr) {
        return nullptr;
    }

    if (persistent || lifeTime > 0.0f) {
        return &lines->Batcher(foreground ? LineBatcherType::ForegroundPersistent
                                          : LineBatcherType::WorldPersistent);
    }

    return &lines->Batcher(foreground ? LineBatcherType::Foreground : LineBatcherType::World);
#else
    (void)world;
    (void)persistent;
    (void)lifeTime;
    (void)foreground;
    return nullptr;
#endif
}

// UE GetDebugLineLifeTime다.
float DebugDrawLifeTime(const LineBatcher& batcher, float lifeTime, bool persistent) noexcept {
    return persistent ? LineBatcherPersistentLifeTime
                      : (lifeTime > 0.0f ? lifeTime : batcher.DefaultLifeTime());
}

bool DebugDrawIsForeground(DebugDepthGroup depthGroup) noexcept {
    return depthGroup == DebugDepthGroup::Foreground;
}

} // namespace

void FlushPersistentDebugLines(World& world) noexcept {
#if ROCKS_DEBUG_DRAWING
    if (LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>(); lines != nullptr) {
        lines->FlushPersistent();
    }
#else
    (void)world;
#endif
}

void DrawDebugString(World& world, const Vec3d& location, StringView text) noexcept {
    DrawDebugString(world, location, text, DebugTextOptions());
}

void DrawDebugString(World& world, const Vec3d& location, StringView text,
                     const DebugTextOptions& options) noexcept {
#if ROCKS_DEBUG_DRAWING
    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>(); texts != nullptr) {
        // 상한은 목록이 알린다. 다른 DrawDebug*처럼 부른 쪽에는 알리지 않는다.
        (void)texts->Add(location, text, options);
    }
#else
    (void)world;
    (void)location;
    (void)text;
    (void)options;
#endif
}

void FlushDebugStrings(World& world) noexcept {
#if ROCKS_DEBUG_DRAWING
    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>(); texts != nullptr) {
        texts->Clear();
    }
#else
    (void)world;
#endif
}

void DrawDebugLine(World& world, const Vec3d& start, const Vec3d& end, Color color, bool persistent,
                   float lifeTime, DebugDepthGroup depthGroup, float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawLine(start, end, color, depthGroup, thickness,
                          DebugDrawLifeTime(*batcher, lifeTime, persistent));
    }
}

void DrawDebugPoint(World& world, const Vec3d& position, float size, Color color, bool persistent,
                    float lifeTime, DebugDepthGroup depthGroup) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawPoint(position, color, size, depthGroup,
                           DebugDrawLifeTime(*batcher, lifeTime, persistent));
    }
}

void DrawDebugDirectionalArrow(World& world, const Vec3d& start, const Vec3d& end, float arrowSize,
                               Color color, bool persistent, float lifeTime,
                               DebugDepthGroup depthGroup, float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawDirectionalArrow(
            start, end, arrowSize <= 0.0f ? DebugDrawDefaultArrowSize : arrowSize, color,
            DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup, thickness);
    }
}

void DrawDebugBox(World& world, const Vec3d& center, const Vec3d& extent, Color color,
                  bool persistent, float lifeTime, DebugDepthGroup depthGroup,
                  float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawBox(center, extent, color, DebugDrawLifeTime(*batcher, lifeTime, persistent),
                         depthGroup, thickness);
    }
}

void DrawDebugBox(World& world, const Vec3d& center, const Vec3d& extent, const Quatd& rotation,
                  Color color, bool persistent, float lifeTime, DebugDepthGroup depthGroup,
                  float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawBox(center, extent, rotation, color,
                         DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup, thickness);
    }
}

void DrawDebugCoordinateSystem(World& world, const Vec3d& location, const Rotator<double>& rotation,
                               float scale, bool persistent, float lifeTime,
                               DebugDepthGroup depthGroup, float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        const Quatd quaternion = rotation.ToQuaternion();
        const float life = DebugDrawLifeTime(*batcher, lifeTime, persistent);
        batcher->DrawLine(location, location + quaternion.GetAxisX() * scale, Color::Red(),
                          depthGroup, thickness, life);
        batcher->DrawLine(location, location + quaternion.GetAxisY() * scale, Color::Green(),
                          depthGroup, thickness, life);
        batcher->DrawLine(location, location + quaternion.GetAxisZ() * scale, Color::Blue(),
                          depthGroup, thickness, life);
    }
}

void DrawDebugCrosshairs(World& world, const Vec3d& location, const Rotator<double>& rotation,
                         float scale, Color color, bool persistent, float lifeTime,
                         DebugDepthGroup depthGroup) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        const Quatd quaternion = rotation.ToQuaternion();
        const float life = DebugDrawLifeTime(*batcher, lifeTime, persistent);
        const Vec3d axes[3] = {quaternion.GetAxisX(), quaternion.GetAxisY(), quaternion.GetAxisZ()};
        for (const Vec3d& axis : axes) {
            const Vec3d half = axis * (DebugDrawCrosshairHalf * scale);
            batcher->DrawLine(location - half, location + half, color, depthGroup, 0.0f, life);
        }
    }
}

void DrawDebugCircle(World& world, const Mat4d& transform, double radius, int32 segments,
                     Color color, bool persistent, float lifeTime, DebugDepthGroup depthGroup,
                     float thickness, bool drawAxis) noexcept {
    LineBatcher* batcher =
        DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup));
    if (batcher == nullptr) {
        return;
    }

    const float life = DebugDrawLifeTime(*batcher, lifeTime, persistent);
    const int32 count = math::Max(segments, DebugDrawMinCircleSegments);
    const double step = math::TwoPi<double> / count;
    const Vec3d center = transform.TransformPoint(Vec3d());
    const Vec3d axisY = transform.GetScaledAxis(1);
    const Vec3d axisZ = transform.GetScaledAxis(2);
    double angle = 0.0;
    for (int32 segment = 0; segment < count; ++segment) {
        const Vec3d vertex1 =
            center + (axisY * math::Cos(angle) + axisZ * math::Sin(angle)) * radius;
        angle += step;
        const Vec3d vertex2 =
            center + (axisY * math::Cos(angle) + axisZ * math::Sin(angle)) * radius;
        batcher->DrawLine(vertex1, vertex2, color, depthGroup, thickness, life);
    }

    if (drawAxis) {
        batcher->DrawLine(center - axisY * radius, center + axisY * radius, color, depthGroup,
                          thickness, life);
        batcher->DrawLine(center - axisZ * radius, center + axisZ * radius, color, depthGroup,
                          thickness, life);
    }
}

void DrawDebugCircle(World& world, const Vec3d& center, double radius, int32 segments, Color color,
                     bool persistent, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                     const Vec3d& yAxis, const Vec3d& zAxis, bool drawAxis) noexcept {
    Mat4d transform = Mat4d::Identity();
    const Vec3d rows[3] = {Vec3d(1.0, 0.0, 0.0), yAxis, zAxis};
    for (int row = 0; row < 3; ++row) {
        transform.At(row, 0) = rows[row].x;
        transform.At(row, 1) = rows[row].y;
        transform.At(row, 2) = rows[row].z;
    }

    transform.At(3, 0) = center.x;
    transform.At(3, 1) = center.y;
    transform.At(3, 2) = center.z;
    DrawDebugCircle(world, transform, radius, segments, color, persistent, lifeTime, depthGroup,
                    thickness, drawAxis);
}

void DrawDebugCircleArc(World& world, const Vec3d& center, float radius, const Vec3d& direction,
                        float angleWidth, int32 segments, Color color, bool persistent,
                        float lifeTime, DebugDepthGroup depthGroup, float thickness) noexcept {
    LineBatcher* batcher =
        DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup));
    if (batcher == nullptr) {
        return;
    }

    const float life = DebugDrawLifeTime(*batcher, lifeTime, persistent);
    const int32 count = math::Max(segments, DebugDrawMinCircleSegments);
    const double step = static_cast<double>(angleWidth) / count * 2.0;
    const Vec3d forward = direction.NormalizedOr(Vec3d());
    Vec3d axisZ;
    Vec3d axisY;
    math::FindBestAxisVectors(forward, axisZ, axisY);
    double angle = -static_cast<double>(angleWidth);
    Vec3d previous = center + (axisY * -math::Sin(angle) + forward * math::Cos(angle)) * radius;
    for (int32 segment = 0; segment < count; ++segment) {
        angle += step;
        const Vec3d next =
            center + (axisY * -math::Sin(angle) + forward * math::Cos(angle)) * radius;
        batcher->DrawLine(previous, next, color, depthGroup, thickness, life);
        previous = next;
    }
}

void DrawDebugSphere(World& world, const Vec3d& center, float radius, int32 segments, Color color,
                     bool persistent, float lifeTime, DebugDepthGroup depthGroup,
                     float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawSphere(center, radius, segments, color,
                            DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup,
                            thickness);
    }
}

void DrawDebugCylinder(World& world, const Vec3d& start, const Vec3d& end, float radius,
                       int32 segments, Color color, bool persistent, float lifeTime,
                       DebugDepthGroup depthGroup, float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawCylinder(start, end, radius, segments, color,
                              DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup,
                              thickness);
    }
}

void DrawDebugCone(World& world, const Vec3d& origin, const Vec3d& direction, float length,
                   float angleWidth, float angleHeight, int32 numSides, Color color,
                   bool persistent, float lifeTime, DebugDepthGroup depthGroup,
                   float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawCone(origin, direction, length, angleWidth, angleHeight, numSides, color,
                          DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup, thickness);
    }
}

void DrawDebugCapsule(World& world, const Vec3d& center, float halfHeight, float radius,
                      const Quatd& rotation, Color color, bool persistent, float lifeTime,
                      DebugDepthGroup depthGroup, float thickness) noexcept {
    if (LineBatcher* batcher =
            DebugDrawBatcher(world, persistent, lifeTime, DebugDrawIsForeground(depthGroup))) {
        batcher->DrawCapsule(center, halfHeight, radius, rotation, color,
                             DebugDrawLifeTime(*batcher, lifeTime, persistent), depthGroup,
                             thickness);
    }
}

void DrawDebugFrustum(World& world, const Mat4d& frustumToWorld, Color color, bool persistent,
                      float lifeTime, DebugDepthGroup depthGroup, float thickness) noexcept {
    Vec3d vertices[DebugDrawFrustumAxisCorners][DebugDrawFrustumAxisCorners]
                  [DebugDrawFrustumAxisCorners];
    for (uint32 z = 0; z < DebugDrawFrustumAxisCorners; ++z) {
        for (uint32 y = 0; y < DebugDrawFrustumAxisCorners; ++y) {
            for (uint32 x = 0; x < DebugDrawFrustumAxisCorners; ++x) {
                const Vec4d unprojected = frustumToWorld.TransformVector4(
                    Vec4d(x != 0 ? -1.0 : 1.0, y != 0 ? -1.0 : 1.0, z != 0 ? 0.0 : 1.0, 1.0));
                vertices[x][y][z] =
                    Vec3d(unprojected.x, unprojected.y, unprojected.z) / unprojected.w;
            }
        }
    }

    const auto line = [&](const Vec3d& a, const Vec3d& b) noexcept {
        DrawDebugLine(world, a, b, color, persistent, lifeTime, depthGroup, thickness);
    };
    line(vertices[0][0][0], vertices[0][0][1]);
    line(vertices[1][0][0], vertices[1][0][1]);
    line(vertices[0][1][0], vertices[0][1][1]);
    line(vertices[1][1][0], vertices[1][1][1]);
    line(vertices[0][0][0], vertices[0][1][0]);
    line(vertices[1][0][0], vertices[1][1][0]);
    line(vertices[0][0][1], vertices[0][1][1]);
    line(vertices[1][0][1], vertices[1][1][1]);
    line(vertices[0][0][0], vertices[1][0][0]);
    line(vertices[0][1][0], vertices[1][1][0]);
    line(vertices[0][0][1], vertices[1][0][1]);
    line(vertices[0][1][1], vertices[1][1][1]);
}

void DrawDebugCamera(World& world, const Vec3d& location, const Rotator<double>& rotation,
                     float fovDegrees, float scale, Color color, bool persistent, float lifeTime,
                     DebugDepthGroup depthGroup) noexcept {
    const double baseScale = DebugDrawCameraBaseScale * scale;
    DrawDebugCoordinateSystem(world, location, rotation, static_cast<float>(baseScale), persistent,
                              lifeTime, depthGroup);
    const Vec3d extent = DebugDrawCameraProportions * baseScale;
    const Quatd quaternion = rotation.ToQuaternion();
    DrawDebugBox(world, location, extent, quaternion, color, persistent, lifeTime, depthGroup);
    const Vec3d axisX = quaternion.GetAxisX();
    const Vec3d axisY = quaternion.GetAxisY();
    const Vec3d axisZ = quaternion.GetAxisZ();
    const Vec3d lens = location + axisX * extent.x;
    const double lensSize = DebugDrawCameraProportions.z * baseScale;
    const double halfLens =
        lensSize * math::Tan(math::DegreesToRadians(static_cast<double>(fovDegrees) * 0.5));
    const Vec3d corners[4] = {lens + axisX * lensSize + axisY * halfLens + axisZ * halfLens,
                              lens + axisX * lensSize + axisY * halfLens - axisZ * halfLens,
                              lens + axisX * lensSize - axisY * halfLens - axisZ * halfLens,
                              lens + axisX * lensSize - axisY * halfLens + axisZ * halfLens};
    for (uint32 corner = 0; corner < 4; ++corner) {
        DrawDebugLine(world, lens, corners[corner], color, persistent, lifeTime, depthGroup);
    }

    for (uint32 corner = 0; corner < 4; ++corner) {
        DrawDebugLine(world, corners[corner], corners[(corner + 1) % 4], color, persistent,
                      lifeTime, depthGroup);
    }
}

void DrawDebugSolidBox(World& world, const Box<double>& box, Color color,
                       const Transform& transform, bool persistent, float lifeTime,
                       DebugDepthGroup depthGroup) noexcept {
    if (LineBatcher* batcher = DebugDrawBatcher(world, persistent, lifeTime, false)) {
        batcher->DrawSolidBox(box, transform, color, depthGroup,
                              DebugDrawLifeTime(*batcher, lifeTime, persistent));
    }
}

void DrawDebugSolidBox(World& world, const Vec3d& center, const Vec3d& extent, Color color,
                       bool persistent, float lifeTime, DebugDepthGroup depthGroup) noexcept {
    DrawDebugSolidBox(world, Box<double>(center - extent, center + extent), color,
                      Transform::Identity(), persistent, lifeTime, depthGroup);
}

void DrawDebugSolidBox(World& world, const Vec3d& center, const Vec3d& extent,
                       const Quatd& rotation, Color color, bool persistent, float lifeTime,
                       DebugDepthGroup depthGroup) noexcept {
    DrawDebugSolidBox(world, Box<double>(-extent, extent), color,
                      Transform(rotation, center, Vec3d(1.0, 1.0, 1.0)), persistent, lifeTime,
                      depthGroup);
}

void DrawDebugMesh(World& world, Span<const Vec3d> vertices, Span<const int32> indices, Color color,
                   bool persistent, float lifeTime, DebugDepthGroup depthGroup) noexcept {
    if (LineBatcher* batcher = DebugDrawBatcher(world, persistent, lifeTime, false)) {
        batcher->DrawMesh(vertices, indices, color, depthGroup,
                          DebugDrawLifeTime(*batcher, lifeTime, persistent));
    }
}

void DrawDebugSolidPlane(World& world, const Plane<double>& plane, const Vec3d& location,
                         float size, Color color, bool persistent, float lifeTime,
                         DebugDepthGroup depthGroup) noexcept {
    DrawDebugSolidPlane(world, plane, location, Vec2d(size, size), color, persistent, lifeTime,
                        depthGroup);
}

void DrawDebugSolidPlane(World& world, const Plane<double>& plane, const Vec3d& location,
                         const Vec2d& extents, Color color, bool persistent, float lifeTime,
                         DebugDepthGroup depthGroup) noexcept {
    // UE PlaneDot = Dot(normal, p) − W다.
    const Vec3d closest = location - plane.normal * (Dot(plane.normal, location) - plane.distance);
    Vec3d u;
    Vec3d v;
    math::FindBestAxisVectors(plane.normal, u, v);
    u = u * extents.y;
    v = v * extents.x;
    const Vec3d vertices[4] = {closest + u + v, closest - u + v, closest + u - v, closest - u - v};
    const int32 indices[6] = {0, 2, 1, 1, 2, 3};
    DrawDebugMesh(world, vertices, indices, color, persistent, lifeTime, depthGroup);
    DrawDebugDirectionalArrow(world, closest, closest + plane.normal * DebugDrawPlaneArrowLength,
                              DebugDrawPlaneArrowSize, Color::White(), persistent, lifeTime,
                              depthGroup);
}

} // namespace rocks
