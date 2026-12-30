#include "WidgetSurfaceShape.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 원통 조각 수의 하한과 상한이다(180도가 상한 — UE NumSegments).
constexpr double MinimumSegments = 4.0;
constexpr double MaximumSegments = 32.0;
constexpr usize CylinderSegmentCapacity = static_cast<usize>(MaximumSegments);
constexpr usize QuadVertices = 4;
constexpr usize QuadIndices = 6;

// 사각형 하나의 삼각형 둘을 적는다. 정점은 좌상, 좌하, 우하, 우상 순서다.
void WriteQuad(uint32* indices, uint32 first) noexcept {
    constexpr uint32 Corners[QuadIndices] = {0, 1, 2, 0, 2, 3};
    for (usize index = 0; index < QuadIndices; ++index) {
        indices[index] = first + Corners[index];
    }
}

// right는 UI의 오른쪽 방향이다(수평 단위 벡터). 법선은 right × 아래쪽이다.
SceneMeshVertex MakeVertex(const Vec2d& at, double z, const Vec3& right, Vec2 uv) noexcept {
    SceneMeshVertex vertex;
    vertex.position =
        Vec3(static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(z));
    vertex.tangent = right;
    vertex.normal = Vec3(-right.y, right.x, 0.0f);
    vertex.uv = uv;
    return vertex;
}

Result<SharedPtr<SceneMesh>> MakePlane(const WidgetSurfaceShape& shape) noexcept {
    const Vec2d left(0.0, static_cast<double>(shape.pivot.x) * shape.size.x);
    const Vec2d right(0.0, left.y - shape.size.x);
    const double top = static_cast<double>(shape.pivot.y) * shape.size.y;
    const double bottom = top - shape.size.y;
    const Vec3 across(0.0f, -1.0f, 0.0f);
    const SceneMeshVertex vertices[QuadVertices] = {MakeVertex(left, top, across, {0.0f, 0.0f}),
                                                    MakeVertex(left, bottom, across, {0.0f, 1.0f}),
                                                    MakeVertex(right, bottom, across, {1.0f, 1.0f}),
                                                    MakeVertex(right, top, across, {1.0f, 0.0f})};
    uint32 indices[QuadIndices];
    WriteQuad(indices, 0);
    SceneMeshDesc desc;
    desc.vertices = Span<const SceneMeshVertex>(vertices, QuadVertices);
    desc.indices = Span<const uint32>(indices, QuadIndices);
    return SceneMesh::TryCreate(desc);
}

Result<SharedPtr<SceneMesh>> MakeCylinder(const WidgetSurfaceShape& shape) noexcept {
    const CylinderArc arc = MakeCylinderArc(shape.size.x, shape.arcDegrees);
    const usize segments = static_cast<usize>(
        MinimumSegments + (MaximumSegments - MinimumSegments) * arc.angle / math::Pi<double>);
    const double offset = arc.chord * (0.5 - static_cast<double>(shape.pivot.x));
    const double top = static_cast<double>(shape.pivot.y) * shape.size.y;
    const double bottom = top - shape.size.y;
    const double step = arc.angle / static_cast<double>(segments);
    const auto at = [&arc, offset](double angle) noexcept {
        return Vec2d(arc.apothem - arc.radius * math::Cos(angle),
                     -offset - arc.radius * math::Sin(angle));
    };
    SceneMeshVertex vertices[CylinderSegmentCapacity * QuadVertices];
    uint32 indices[CylinderSegmentCapacity * QuadIndices];
    Vec3 previous;
    for (usize segment = 0; segment < segments; ++segment) {
        const double angle = arc.angle * -0.5 + static_cast<double>(segment) * step;
        const Vec2d from = at(angle);
        const Vec2d to = at(angle + step);
        const Vec2d along = to - from;
        const double length = math::Sqrt(along.x * along.x + along.y * along.y);
        const Vec3 across(static_cast<float>(along.x / length),
                          static_cast<float>(along.y / length), 0.0f);
        // 조각의 시작은 앞 조각의 방향을 쓴다(UE와 같다).
        const Vec3 start = segment == 0 ? across : previous;
        const float left = static_cast<float>(segment) / static_cast<float>(segments);
        const float right = static_cast<float>(segment + 1) / static_cast<float>(segments);
        const usize first = segment * QuadVertices;
        vertices[first] = MakeVertex(from, top, start, {left, 0.0f});
        vertices[first + 1] = MakeVertex(from, bottom, start, {left, 1.0f});
        vertices[first + 2] = MakeVertex(to, bottom, across, {right, 1.0f});
        vertices[first + 3] = MakeVertex(to, top, across, {right, 0.0f});
        WriteQuad(indices + segment * QuadIndices, static_cast<uint32>(first));
        previous = across;
    }

    SceneMeshDesc desc;
    desc.vertices = Span<const SceneMeshVertex>(vertices, segments * QuadVertices);
    desc.indices = Span<const uint32>(indices, segments * QuadIndices);
    return SceneMesh::TryCreate(desc);
}

} // namespace

CylinderArc MakeCylinderArc(double arcLength, double degrees) noexcept {
    CylinderArc arc;
    arc.angle = math::DegreesToRadians(degrees);
    arc.radius = arcLength / arc.angle;
    arc.apothem = arc.radius * math::Cos(arc.angle * 0.5);
    arc.chord = 2.0 * arc.radius * math::Sin(arc.angle * 0.5);
    return arc;
}

Result<SharedPtr<SceneMesh>> MakeWidgetSurfaceMesh(const WidgetSurfaceShape& shape) noexcept {
    if (!(shape.size.x > 0.0f) || !(shape.size.y > 0.0f)) {
        return Result<SharedPtr<SceneMesh>>::Failure(ErrorCode::InvalidArgument);
    }

    return shape.mode == WidgetGeometryMode::Cylinder ? MakeCylinder(shape) : MakePlane(shape);
}

} // namespace rocks::ui
