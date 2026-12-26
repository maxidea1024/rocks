#include <World/Debug/LineBatcher.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Time/GameClock.h>
#include <World/WorldLog.h>

// World 디버그 선 묶음이다(Docs/Design/Renderer 39.5d절 RS13d1 — UE LineBatchComponent.cpp의 식).
namespace rocks {

namespace {

// 원·구·원뿔의 최소 변 수다(UE 같은 하한).
constexpr int32 LineBatcherMinCircleSides = 2;
constexpr int32 LineBatcherMinSphereSegments = 4;
constexpr int32 LineBatcherMinConeSides = 4;
// capsule 원 변 수다(UE DrawCollisionSides).
constexpr int32 LineBatcherCapsuleSides = 16;
// capsule 축 반 길이 하한이다(UE Max(HalfHeight − Radius, 1)).
constexpr float LineBatcherCapsuleMinHalfAxis = 1.0f;
// 꽉 찬 상자 꼭짓점·index 수다.
constexpr usize LineBatcherSolidBoxVertices = 8;
constexpr usize LineBatcherSolidBoxIndices = 36;
constexpr uint32 LineBatcherTriangleCorners = 3;
// 반지름 1 정이십면체의 꼭짓점이다. (±짧은 쪽, ±긴 쪽, 0)과 그 축을 돌린 것이다.
constexpr double LineBatcherSphereShort = 0.5257311121191336;
constexpr double LineBatcherSphereLong = 0.8506508083520399;
constexpr usize LineBatcherSolidSphereVertices = 12;

// 지울 항목을 빼고 남은 순서를 지킨다.
template <typename T, typename Predicate>
void LineBatcherRemoveWhere(Array<T>& items, Predicate remove) noexcept {
    usize kept = 0;
    for (usize index = 0; index < items.Size(); ++index) {
        if (!remove(items[index])) {
            if (kept != index) {
                items[kept] = items[index];
            }

            ++kept;
        }
    }

    (void)items.TryResize(kept);
}

// 수명이 0보다 큰 항목의 수명을 줄여 0 이하가 되면 참(뺄 항목)이다.
template <typename T>
bool LineBatcherExpireAfter(T& item, float seconds) noexcept {
    if (item.remainingLifeTime <= 0.0f) {
        return false;
    }

    item.remainingLifeTime -= seconds;
    return item.remainingLifeTime <= 0.0f;
}

} // namespace

LineBatcher::LineBatcher(Allocator& allocator) noexcept
    : lines_(allocator), points_(allocator), triangles_(allocator) {
}

uint64 LineBatcher::CurrentFrame() const noexcept {
    return clock_ != nullptr ? clock_->FrameIndex() : 0;
}

void LineBatcher::ReportLimit(const char* kind) noexcept {
    if (!limitReported_) {
        limitReported_ = true;
        Log::Warning(
            LogWorld,
            "A debug line batcher reached its {Kind} limit; further items of that kind are "
            "not drawn (reported once per batcher)",
            kind);
    }
}

bool LineBatcher::PushLine(const BatchedLine& line) noexcept {
    if (lines_.Size() >= LineBatcherMaxLines || !lines_.TryPushBack(line)) {
        ReportLimit("lines");
        return false;
    }

    return true;
}

void LineBatcher::DrawLine(const Vec3d& start, const Vec3d& end, Color color,
                           DebugDepthGroup depthGroup, float thickness, float lifeTime,
                           uint32 batchId) noexcept {
    (void)PushLine(
        BatchedLine{start, end, color, thickness, lifeTime, depthGroup, batchId, CurrentFrame()});
}

void LineBatcher::DrawLines(Span<const BatchedLine> lines) noexcept {
    const uint64 frame = CurrentFrame();
    for (BatchedLine line : lines) {
        line.frame = frame;
        if (!PushLine(line)) {
            return;
        }
    }
}

void LineBatcher::DrawPoint(const Vec3d& position, Color color, float size,
                            DebugDepthGroup depthGroup, float lifeTime, uint32 batchId) noexcept {
    if (points_.Size() >= LineBatcherMaxPoints ||
        !points_.TryPushBack(
            BatchedPoint{position, color, size, lifeTime, depthGroup, batchId, CurrentFrame()})) {
        ReportLimit("points");
    }
}

void LineBatcher::DrawTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c, Color color,
                               DebugDepthGroup depthGroup, float lifeTime,
                               uint32 batchId) noexcept {
    if (triangles_.Size() >= LineBatcherMaxTriangles ||
        !triangles_.TryPushBack(
            BatchedTriangle{a, b, c, color, lifeTime, depthGroup, batchId, CurrentFrame()})) {
        ReportLimit("triangles");
    }
}

void LineBatcher::DrawMesh(Span<const Vec3d> vertices, Span<const int32> indices, Color color,
                           DebugDepthGroup depthGroup, float lifeTime, uint32 batchId) noexcept {
    if (indices.Size() % LineBatcherTriangleCorners != 0) {
        Log::Error(LogWorld,
                   "A debug mesh has {Count} indices (not a triangle list); it is not drawn",
                   indices.Size());
        return;
    }

    for (const int32 index : indices) {
        if (index < 0 || static_cast<usize>(index) >= vertices.Size()) {
            Log::Error(
                LogWorld,
                "A debug mesh index {Index} is outside its {Count} vertices; it is not drawn",
                index, vertices.Size());
            return;
        }
    }

    const usize triangles = indices.Size() / LineBatcherTriangleCorners;
    if (triangles_.Size() + triangles > LineBatcherMaxTriangles ||
        !triangles_.TryEnsureCapacity(triangles_.Size() + triangles)) {
        ReportLimit("triangles");
        return;
    }

    const uint64 frame = CurrentFrame();
    for (usize triangle = 0; triangle < triangles; ++triangle) {
        const usize first = triangle * LineBatcherTriangleCorners;
        (void)triangles_.TryPushBack(
            BatchedTriangle{vertices[static_cast<usize>(indices[first])],
                            vertices[static_cast<usize>(indices[first + 1])],
                            vertices[static_cast<usize>(indices[first + 2])], color, lifeTime,
                            depthGroup, batchId, frame});
    }
}

void LineBatcher::DrawBox(const Box<double>& box, const Mat4d& transform, Color color,
                          DebugDepthGroup depthGroup, uint32 batchId) noexcept {
    const Vec3d bounds[2] = {box.min, box.max};
    const auto add = [&](const Vec3d& p, const Vec3d& q) noexcept {
        DrawLine(transform.TransformPoint(p), transform.TransformPoint(q), color, depthGroup, 0.0f,
                 defaultLifeTime_, batchId);
    };
    for (int32 ai = 0; ai < 2; ++ai) {
        for (int32 aj = 0; aj < 2; ++aj) {
            add(Vec3d(bounds[ai].x, bounds[aj].y, bounds[0].z),
                Vec3d(bounds[ai].x, bounds[aj].y, bounds[1].z));
            add(Vec3d(bounds[0].x, bounds[ai].y, bounds[aj].z),
                Vec3d(bounds[1].x, bounds[ai].y, bounds[aj].z));
            add(Vec3d(bounds[aj].x, bounds[0].y, bounds[ai].z),
                Vec3d(bounds[aj].x, bounds[1].y, bounds[ai].z));
        }
    }
}

void LineBatcher::DrawBox(const Vec3d& center, const Vec3d& extent, Color color, float lifeTime,
                          DebugDepthGroup depthGroup, float thickness, uint32 batchId) noexcept {
    DrawBox(center, extent, Quatd::Identity(), color, lifeTime, depthGroup, thickness, batchId);
}

void LineBatcher::DrawBox(const Vec3d& center, const Vec3d& extent, const Quatd& rotation,
                          Color color, float lifeTime, DebugDepthGroup depthGroup, float thickness,
                          uint32 batchId) noexcept {
    const double x = extent.x;
    const double y = extent.y;
    const double z = extent.z;
    // UE 순서: 위 사각형 넷, 아래 사각형 넷, 세로 넷이다.
    const Vec3d corners[12][2] = {
        {Vec3d(x, y, z), Vec3d(x, -y, z)},     {Vec3d(x, -y, z), Vec3d(-x, -y, z)},
        {Vec3d(-x, -y, z), Vec3d(-x, y, z)},   {Vec3d(-x, y, z), Vec3d(x, y, z)},
        {Vec3d(x, y, -z), Vec3d(x, -y, -z)},   {Vec3d(x, -y, -z), Vec3d(-x, -y, -z)},
        {Vec3d(-x, -y, -z), Vec3d(-x, y, -z)}, {Vec3d(-x, y, -z), Vec3d(x, y, -z)},
        {Vec3d(x, y, z), Vec3d(x, y, -z)},     {Vec3d(x, -y, z), Vec3d(x, -y, -z)},
        {Vec3d(-x, -y, z), Vec3d(-x, -y, -z)}, {Vec3d(-x, y, z), Vec3d(-x, y, -z)}};
    for (const auto& edge : corners) {
        DrawLine(center + rotation.RotateVector(edge[0]), center + rotation.RotateVector(edge[1]),
                 color, depthGroup, thickness, lifeTime, batchId);
    }
}

void LineBatcher::DrawSolidBox(const Box<double>& box, const Transform& transform, Color color,
                               DebugDepthGroup depthGroup, float lifeTime,
                               uint32 batchId) noexcept {
    const Vec3d vertices[LineBatcherSolidBoxVertices] = {
        transform.TransformPoint(Vec3d(box.min.x, box.min.y, box.max.z)),
        transform.TransformPoint(Vec3d(box.max.x, box.min.y, box.max.z)),
        transform.TransformPoint(Vec3d(box.min.x, box.min.y, box.min.z)),
        transform.TransformPoint(Vec3d(box.max.x, box.min.y, box.min.z)),
        transform.TransformPoint(Vec3d(box.min.x, box.max.y, box.max.z)),
        transform.TransformPoint(Vec3d(box.max.x, box.max.y, box.max.z)),
        transform.TransformPoint(Vec3d(box.min.x, box.max.y, box.min.z)),
        transform.TransformPoint(Vec3d(box.max.x, box.max.y, box.min.z))};
    // UE 시계 방향 index다.
    const int32 indices[LineBatcherSolidBoxIndices] = {3, 2, 0, 3, 0, 1, 7, 3, 1, 7, 1, 5,
                                                       6, 7, 5, 6, 5, 4, 2, 6, 4, 2, 4, 0,
                                                       1, 0, 4, 1, 4, 5, 7, 6, 2, 7, 2, 3};
    DrawMesh(vertices, indices, color, depthGroup, lifeTime, batchId);
}

void LineBatcher::DrawDirectionalArrow(const Mat4d& arrowToWorld, Color color, float length,
                                       float arrowSize, DebugDepthGroup depthGroup,
                                       uint32 batchId) noexcept {
    const Vec3d tip = arrowToWorld.TransformPoint(Vec3d(length, 0.0, 0.0));
    const double back = static_cast<double>(length) - arrowSize;
    const double size = arrowSize;
    const Vec3d ends[5] = {Vec3d(), Vec3d(back, size, size), Vec3d(back, size, -size),
                           Vec3d(back, -size, size), Vec3d(back, -size, -size)};
    for (const Vec3d& end : ends) {
        DrawLine(tip, arrowToWorld.TransformPoint(end), color, depthGroup, 0.0f, defaultLifeTime_,
                 batchId);
    }
}

void LineBatcher::DrawDirectionalArrow(const Vec3d& start, const Vec3d& end, float arrowSize,
                                       Color color, float lifeTime, DebugDepthGroup depthGroup,
                                       float thickness, uint32 batchId) noexcept {
    const Vec3d direction = (end - start).NormalizedOr(Vec3d());
    Vec3d up(0.0, 0.0, 1.0);
    Vec3d right = Cross(direction, up);
    // UE: Right가 단위 벡터가 아니면(방향이 ±Z) 최선 축을 쓴다.
    if (math::Abs(right.Length() - 1.0) > math::KindaSmallNumber<double>) {
        math::FindBestAxisVectors(direction, up, right);
    }

    const double arrowSqrt = math::Sqrt(static_cast<double>(arrowSize));
    DrawLine(start, end, color, depthGroup, thickness, lifeTime, batchId);
    // TM(dir, right, up)로 (−√s, ±√s, 0)을 옮긴다.
    DrawLine(end, end + direction * -arrowSqrt + right * arrowSqrt, color, depthGroup, thickness,
             lifeTime, batchId);
    DrawLine(end, end + direction * -arrowSqrt + right * -arrowSqrt, color, depthGroup, thickness,
             lifeTime, batchId);
}

void LineBatcher::AddCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color,
                            float radius, int32 numSides, float lifeTime,
                            DebugDepthGroup depthGroup, float thickness, uint32 batchId) noexcept {
    const int32 sides = math::Max(numSides, LineBatcherMinCircleSides);
    const double step = math::TwoPi<double> / sides;
    Vec3d last = base + x * radius;
    for (int32 side = 0; side < sides; ++side) {
        const double angle = step * (side + 1);
        const Vec3d vertex = base + (x * math::Cos(angle) + y * math::Sin(angle)) * radius;
        DrawLine(last, vertex, color, depthGroup, thickness, lifeTime, batchId);
        last = vertex;
    }
}

void LineBatcher::AddHalfCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color,
                                float radius, int32 numSides, float lifeTime,
                                DebugDepthGroup depthGroup, float thickness,
                                uint32 batchId) noexcept {
    const int32 sides = math::Max(numSides, LineBatcherMinCircleSides);
    const double step = math::TwoPi<double> / sides;
    Vec3d last = base + x * radius;
    for (int32 side = 0; side < sides / 2; ++side) {
        const double angle = step * (side + 1);
        const Vec3d vertex = base + (x * math::Cos(angle) + y * math::Sin(angle)) * radius;
        DrawLine(last, vertex, color, depthGroup, thickness, lifeTime, batchId);
        last = vertex;
    }
}

void LineBatcher::DrawCircle(const Vec3d& base, const Vec3d& x, const Vec3d& y, Color color,
                             float radius, int32 numSides, DebugDepthGroup depthGroup,
                             uint32 batchId) noexcept {
    AddCircle(base, x, y, color, radius, numSides, defaultLifeTime_, depthGroup, 0.0f, batchId);
}

void LineBatcher::DrawSphere(const Vec3d& center, float radius, int32 segments, Color color,
                             float lifeTime, DebugDepthGroup depthGroup, float thickness,
                             uint32 batchId) noexcept {
    const int32 count = math::Max(segments, LineBatcherMinSphereSegments);
    const double step = math::TwoPi<double> / count;
    double latitude = step;
    double sinY1 = 0.0;
    double cosY1 = 1.0;
    for (int32 row = 0; row < count; ++row) {
        const double sinY2 = math::Sin(latitude);
        const double cosY2 = math::Cos(latitude);
        Vec3d vertex1 = Vec3d(sinY1, 0.0, cosY1) * radius + center;
        Vec3d vertex3 = Vec3d(sinY2, 0.0, cosY2) * radius + center;
        double longitude = step;
        for (int32 column = 0; column < count; ++column) {
            const double sinX = math::Sin(longitude);
            const double cosX = math::Cos(longitude);
            const Vec3d vertex2 = Vec3d(cosX * sinY1, sinX * sinY1, cosY1) * radius + center;
            const Vec3d vertex4 = Vec3d(cosX * sinY2, sinX * sinY2, cosY2) * radius + center;
            DrawLine(vertex1, vertex2, color, depthGroup, thickness, lifeTime, batchId);
            DrawLine(vertex1, vertex3, color, depthGroup, thickness, lifeTime, batchId);
            vertex1 = vertex2;
            vertex3 = vertex4;
            longitude += step;
        }

        sinY1 = sinY2;
        cosY1 = cosY2;
        latitude += step;
    }
}

void LineBatcher::DrawSolidSphere(const Vec3d& center, float radius, Color color,
                                  DebugDepthGroup depthGroup, float lifeTime,
                                  uint32 batchId) noexcept {
    const double a = LineBatcherSphereShort * radius;
    const double b = LineBatcherSphereLong * radius;
    const Vec3d vertices[LineBatcherSolidSphereVertices] = {
        center + Vec3d(-a, b, 0.0),  center + Vec3d(a, b, 0.0),   center + Vec3d(-a, -b, 0.0),
        center + Vec3d(a, -b, 0.0),  center + Vec3d(0.0, -a, b),  center + Vec3d(0.0, a, b),
        center + Vec3d(0.0, -a, -b), center + Vec3d(0.0, a, -b),  center + Vec3d(b, 0.0, -a),
        center + Vec3d(b, 0.0, a),   center + Vec3d(-b, 0.0, -a), center + Vec3d(-b, 0.0, a)};
    // UE 시계 방향 index다.
    const int32 indices[] = {0,  5,  11, 0,  1,  5, 0, 7, 1, 0,  10, 7, 0,  11, 10, 1, 9, 5, 5, 4,
                             11, 11, 2,  10, 10, 6, 7, 7, 8, 1,  3,  4, 9,  3,  2,  4, 3, 6, 2, 3,
                             8,  6,  3,  9,  8,  4, 5, 9, 2, 11, 4,  6, 10, 2,  8,  7, 6, 9, 1, 8};
    DrawMesh(vertices, indices, color, depthGroup, lifeTime, batchId);
}

void LineBatcher::DrawCylinder(const Vec3d& start, const Vec3d& end, float radius, int32 segments,
                               Color color, float lifeTime, DebugDepthGroup depthGroup,
                               float thickness, uint32 batchId) noexcept {
    const int32 count = math::Max(segments, LineBatcherMinSphereSegments);
    const double step = math::TwoPi<double> / count;
    const Vec3d axis = (end - start).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    Vec3d perpendicular;
    Vec3d unused;
    math::FindBestAxisVectors(axis, perpendicular, unused);
    Vec3d p1 = perpendicular * radius + start;
    Vec3d p3 = perpendicular * radius + end;
    double angle = step;
    for (int32 segment = 0; segment < count; ++segment) {
        // UE RotateAngleAxis(각, 축)과 같은 회전이다(축-각 quaternion).
        const Vec3d offset =
            Quatd::FromUnitAxisAngle(axis, angle).RotateVector(perpendicular) * radius;
        const Vec3d p2 = offset + start;
        const Vec3d p4 = offset + end;
        DrawLine(p2, p4, color, depthGroup, thickness, lifeTime, batchId);
        DrawLine(p1, p2, color, depthGroup, thickness, lifeTime, batchId);
        DrawLine(p3, p4, color, depthGroup, thickness, lifeTime, batchId);
        p1 = p2;
        p3 = p4;
        angle += step;
    }
}

void LineBatcher::DrawCone(const Vec3d& origin, const Vec3d& direction, float length,
                           float angleWidth, float angleHeight, int32 numSides, Color color,
                           float lifeTime, DebugDepthGroup depthGroup, float thickness,
                           uint32 batchId) noexcept {
    const int32 sides = math::Max(numSides, LineBatcherMinConeSides);
    const double small = math::KindaSmallNumber<double>;
    const double angle1 = math::Clamp<double>(angleHeight, small, math::Pi<double> - small);
    const double angle2 = math::Clamp<double>(angleWidth, small, math::Pi<double> - small);
    const Vec3d axisX = direction.NormalizedOr(Vec3d());
    Vec3d axisY;
    Vec3d axisZ;
    math::FindBestAxisVectors(axisX, axisY, axisZ);
    // 원뿔 → 월드: scale length 뒤 (axisX, axisY, axisZ, origin) 축이다.
    const auto toWorld = [&](const Vec3d& local) noexcept {
        return origin + (axisX * local.x + axisY * local.y + axisZ * local.z) * length;
    };
    Vec3d first;
    Vec3d previous;
    Vec3d current;
    for (int32 side = 0; side < sides; ++side) {
        const double azimuth = math::TwoPi<double> * side / sides;
        current = toWorld(math::ConeVertex(angle1, angle2, azimuth));
        DrawLine(origin, current, color, depthGroup, thickness, lifeTime, batchId);
        if (side > 0) {
            DrawLine(previous, current, color, depthGroup, thickness, lifeTime, batchId);
        } else {
            first = current;
        }

        previous = current;
    }

    DrawLine(current, first, color, depthGroup, thickness, lifeTime, batchId);
}

void LineBatcher::DrawCapsule(const Vec3d& center, float halfHeight, float radius,
                              const Quatd& rotation, Color color, float lifeTime,
                              DebugDepthGroup depthGroup, float thickness,
                              uint32 batchId) noexcept {
    const Vec3d axisX = rotation.GetAxisX();
    const Vec3d axisY = rotation.GetAxisY();
    const Vec3d axisZ = rotation.GetAxisZ();
    const double halfAxis = math::Max(halfHeight - radius, LineBatcherCapsuleMinHalfAxis);
    const Vec3d top = center + axisZ * halfAxis;
    const Vec3d bottom = center - axisZ * halfAxis;
    const int32 sides = LineBatcherCapsuleSides;
    AddCircle(top, axisX, axisY, color, radius, sides, lifeTime, depthGroup, thickness, batchId);
    AddCircle(bottom, axisX, axisY, color, radius, sides, lifeTime, depthGroup, thickness, batchId);
    AddHalfCircle(top, axisY, axisZ, color, radius, sides, lifeTime, depthGroup, thickness,
                  batchId);
    AddHalfCircle(top, axisX, axisZ, color, radius, sides, lifeTime, depthGroup, thickness,
                  batchId);
    AddHalfCircle(bottom, axisY, -axisZ, color, radius, sides, lifeTime, depthGroup, thickness,
                  batchId);
    AddHalfCircle(bottom, axisX, -axisZ, color, radius, sides, lifeTime, depthGroup, thickness,
                  batchId);
    const Vec3d offsets[4] = {axisX * radius, axisX * -radius, axisY * radius, axisY * -radius};
    for (const Vec3d& offset : offsets) {
        DrawLine(top + offset, bottom + offset, color, depthGroup, thickness, lifeTime, batchId);
    }
}

void LineBatcher::Flush() noexcept {
    lines_.Clear();
    points_.Clear();
    triangles_.Clear();
}

void LineBatcher::ClearBatch(uint32 batchId) noexcept {
    if (batchId == LineBatcherNoBatchId) {
        return;
    }

    LineBatcherRemoveWhere(
        lines_, [&](const BatchedLine& line) noexcept { return line.batchId == batchId; });
    LineBatcherRemoveWhere(
        points_, [&](const BatchedPoint& point) noexcept { return point.batchId == batchId; });
    LineBatcherRemoveWhere(triangles_, [&](const BatchedTriangle& triangle) noexcept {
        return triangle.batchId == batchId;
    });
}

void LineBatcher::Tick(float seconds) noexcept {
    LineBatcherRemoveWhere(
        lines_, [&](BatchedLine& line) noexcept { return LineBatcherExpireAfter(line, seconds); });
    LineBatcherRemoveWhere(points_, [&](BatchedPoint& point) noexcept {
        return LineBatcherExpireAfter(point, seconds);
    });
    LineBatcherRemoveWhere(triangles_, [&](BatchedTriangle& triangle) noexcept {
        return LineBatcherExpireAfter(triangle, seconds);
    });
}

void LineBatcher::RemoveBefore(uint64 frame) noexcept {
    LineBatcherRemoveWhere(lines_,
                           [&](const BatchedLine& line) noexcept { return line.frame < frame; });
    LineBatcherRemoveWhere(points_,
                           [&](const BatchedPoint& point) noexcept { return point.frame < frame; });
    LineBatcherRemoveWhere(triangles_, [&](const BatchedTriangle& triangle) noexcept {
        return triangle.frame < frame;
    });
}

} // namespace rocks
