#include <GameplayDebugger/GameplayDebuggerReport.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 항목 하나의 보고서다(Docs/Design/GameplayDebugger 3.1절).
namespace rocks {

namespace {

// 화살표 촉의 크기다(cm).
constexpr float ArrowHeadSize = 10.0f;
constexpr usize MinPolygonVertices = 3;

bool IsLength(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

bool IsDirection(const Vec3d& value) noexcept {
    return value.IsFinite() && value.LengthSquared() > 0.0;
}

} // namespace

GameplayDebuggerReport::GameplayDebuggerReport(Allocator& allocator) noexcept
    : texts_(allocator), shapes_(allocator), vertices_(allocator) {
}

GameplayDebuggerLine GameplayDebuggerReport::Line() noexcept {
    texts_.BeginLine();
    return GameplayDebuggerLine(texts_);
}

void GameplayDebuggerReport::BeginColumns(float x) noexcept {
    texts_.BeginColumns(x);
}

void GameplayDebuggerReport::BeginColumn(float x) noexcept {
    texts_.BeginColumn(x);
}

void GameplayDebuggerReport::EndColumns() noexcept {
    texts_.EndColumns();
}

void GameplayDebuggerReport::AddPoint(const Vec3d& center, float radius, Color color,
                                      StringView text) noexcept {
    if (center.IsFinite() && IsLength(radius)) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Point;
        shape.color = color;
        shape.location = center;
        shape.radius = radius;
        Push(shape, center, text);
    }
}

void GameplayDebuggerReport::AddSegment(const Vec3d& start, const Vec3d& end, Color color,
                                        StringView text) noexcept {
    if (start.IsFinite() && end.IsFinite()) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Segment;
        shape.color = color;
        shape.location = start;
        shape.extent = end;
        Push(shape, (start + end) * 0.5, text);
    }
}

void GameplayDebuggerReport::AddArrow(const Vec3d& start, const Vec3d& end, Color color,
                                      StringView text) noexcept {
    if (start.IsFinite() && end.IsFinite()) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Arrow;
        shape.color = color;
        shape.location = start;
        shape.extent = end;
        shape.radius = ArrowHeadSize;
        Push(shape, (start + end) * 0.5, text);
    }
}

void GameplayDebuggerReport::AddBox(const Vec3d& center, const Vec3d& halfExtent,
                                    const Quatd& rotation, Color color, StringView text) noexcept {
    if (center.IsFinite() && halfExtent.IsFinite() && rotation.IsFinite()) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Box;
        shape.color = color;
        shape.location = center;
        shape.extent = halfExtent;
        shape.rotation = rotation;
        Push(shape, center, text);
    }
}

void GameplayDebuggerReport::AddCylinder(const Vec3d& center, float radius, float halfHeight,
                                         Color color, StringView text) noexcept {
    if (center.IsFinite() && IsLength(radius) && IsLength(halfHeight)) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Cylinder;
        shape.color = color;
        shape.location = center;
        shape.extent = Vec3d(0.0, 0.0, halfHeight);
        shape.radius = radius;
        Push(shape, center, text);
    }
}

void GameplayDebuggerReport::AddCapsule(const Vec3d& center, float radius, float halfHeight,
                                        const Quatd& rotation, Color color,
                                        StringView text) noexcept {
    if (center.IsFinite() && rotation.IsFinite() && IsLength(radius) && IsLength(halfHeight)) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Capsule;
        shape.color = color;
        shape.location = center;
        shape.extent = Vec3d(0.0, 0.0, halfHeight);
        shape.rotation = rotation;
        shape.radius = radius;
        Push(shape, center, text);
    }
}

void GameplayDebuggerReport::AddCone(const Vec3d& apex, const Vec3d& direction, float length,
                                     Color color, StringView text) noexcept {
    if (apex.IsFinite() && IsDirection(direction) && IsLength(length)) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Cone;
        shape.color = color;
        shape.location = apex;
        shape.extent = direction;
        shape.radius = length;
        Push(shape, apex, text);
    }
}

void GameplayDebuggerReport::AddCircle(const Vec3d& center, const Vec3d& normal, float radius,
                                       Color color, StringView text) noexcept {
    if (center.IsFinite() && IsDirection(normal) && IsLength(radius)) {
        GameplayDebuggerShape shape;
        shape.kind = GameplayDebuggerShapeKind::Circle;
        shape.color = color;
        shape.location = center;
        shape.extent = normal;
        shape.radius = radius;
        Push(shape, center, text);
    }
}

void GameplayDebuggerReport::AddPolygon(Span<const Vec3d> vertices, Color color,
                                        StringView text) noexcept {
    if (vertices.Size() < MinPolygonVertices) {
        return;
    }

    Vec3d center{};
    for (const Vec3d& vertex : vertices) {
        center += vertex / static_cast<double>(vertices.Size());
    }

    if (!center.IsFinite()) {
        return;
    }

    GameplayDebuggerShape shape;
    shape.kind = GameplayDebuggerShapeKind::Polygon;
    shape.color = color;
    shape.location = center;
    shape.firstVertex = vertices_.Size();
    shape.vertexCount = vertices.Size();
    if (shapes_.Size() >= GameplayDebuggerMaxShapes || !vertices_.TryAppend(vertices)) {
        incomplete_ = true;
        return;
    }

    Push(shape, center, text);
}

void GameplayDebuggerReport::AddLabel(const Vec3d& location, StringView text,
                                      Color color) noexcept {
    texts_.AddLabel(location, text, color);
}

void GameplayDebuggerReport::AddLabelAbove(const Vec3d& location, StringView text,
                                           Color color) noexcept {
    texts_.AddLabel(location, text, color, DebugTextAnchor::BottomCenter);
}

Span<const Vec3d>
GameplayDebuggerReport::VerticesOf(const GameplayDebuggerShape& shape) const noexcept {
    return Span<const Vec3d>(vertices_.Data() + shape.firstVertex, shape.vertexCount);
}

void GameplayDebuggerReport::Clear() noexcept {
    texts_.Clear();
    shapes_.Clear();
    vertices_.Clear();
    incomplete_ = false;
}

void GameplayDebuggerReport::Push(const GameplayDebuggerShape& shape, const Vec3d& textLocation,
                                  StringView text) noexcept {
    if (shapes_.Size() >= GameplayDebuggerMaxShapes || !shapes_.TryPushBack(shape)) {
        incomplete_ = true;
        return;
    }

    texts_.AddLabel(textLocation, text, shape.color);
}

} // namespace rocks
