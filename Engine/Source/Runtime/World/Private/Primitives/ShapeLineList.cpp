#include <Core/Math/MathUtility.h>
#include <World/Primitives/ShapeLineList.h>

// 모양 선이다(UE PrimitiveDrawingUtils.cpp).
namespace rocks {

namespace {

// 원의 변 수다(UE FMath::Clamp<int32>(Radius / 4, 16, 64)).
constexpr double CircleSideLength = 4.0;
constexpr int32 MinCircleSides = 16;
constexpr int32 MaxCircleSides = 64;
// 캡슐 원기둥의 세로 선 수다(UE DrawWireCapsule).
constexpr int32 CapsuleSideLines = 4;
// 원뿔의 옆선 수와 끝 구면의 호다(UE FAudioComponentVisualizer가 넘기는 값: 옆선 넷마다 호 하나).
constexpr int32 ConeSideLines = 16;
constexpr int32 ConeArcStep = 4;
constexpr int32 ConeArcSides = 10;
constexpr double MaxConeHalfAngle = 180.0;

int32 CircleSides(double radius) noexcept {
    return math::Clamp(static_cast<int32>(math::Min(radius / CircleSideLength,
                                                    static_cast<double>(MaxCircleSides))),
                       MinCircleSides, MaxCircleSides);
}

} // namespace

void ShapeLineList::AddLine(const Vec3d& start, const Vec3d& end, Color color,
                            float thickness) noexcept {
    Add({.start = start, .end = end, .color = color, .thickness = thickness});
}

void ShapeLineList::Add(const ShapeLine& line) noexcept {
    failed_ = failed_ || !lines_.TryPushBack(line);
}

void ShapeLineList::AddArc(const Vec3d& center, const Vec3d& x, const Vec3d& y, double radius,
                           int32 sides, double startAngle, double span, Color color,
                           float thickness) noexcept {
    const auto point = [&](double angle) noexcept {
        return center + (x * math::Cos(angle) + y * math::Sin(angle)) * radius;
    };
    const double step = span / sides;
    Vec3d last = point(startAngle);
    for (int32 side = 0; side < sides; ++side) {
        const Vec3d next = point(startAngle + step * (side + 1));
        AddLine(last, next, color, thickness);
        last = next;
    }
}

void ShapeLineList::AddBox(const Mat4d& toWorld, const Vec3d& halfExtent, Color color,
                           float thickness) noexcept {
    const Vec3d bounds[2] = {-halfExtent, halfExtent};
    const auto edge = [&](const Vec3d& from, const Vec3d& to) noexcept {
        AddLine(toWorld.TransformPoint(from), toWorld.TransformPoint(to), color, thickness);
    };
    for (int32 i = 0; i < 2; ++i) {
        for (int32 j = 0; j < 2; ++j) {
            edge(Vec3d(bounds[i].x, bounds[j].y, bounds[0].z),
                 Vec3d(bounds[i].x, bounds[j].y, bounds[1].z));
            edge(Vec3d(bounds[0].x, bounds[i].y, bounds[j].z),
                 Vec3d(bounds[1].x, bounds[i].y, bounds[j].z));
            edge(Vec3d(bounds[j].x, bounds[0].y, bounds[i].z),
                 Vec3d(bounds[j].x, bounds[1].y, bounds[i].z));
        }
    }
}

void ShapeLineList::AddSphere(const Vec3d& center, const ShapeAxes& axes, double radius,
                              Color color, float thickness) noexcept {
    const int32 sides = CircleSides(radius);
    const double full = math::TwoPi<double>;
    AddArc(center, axes.x, axes.y, radius, sides, 0.0, full, color, thickness);
    AddArc(center, axes.x, axes.z, radius, sides, 0.0, full, color, thickness);
    AddArc(center, axes.y, axes.z, radius, sides, 0.0, full, color, thickness);
}

void ShapeLineList::AddCapsule(const Vec3d& center, const ShapeAxes& axes, double radius,
                               double halfHeight, Color color, float thickness,
                               int32 sides) noexcept {
    if (sides <= 0) {
        sides = CircleSides(radius);
    }

    const double capRadius = math::Clamp(radius, 0.0, halfHeight);
    const double sideHalf = math::Max(0.0, halfHeight - capRadius);
    const Vec3d top = center + axes.z * sideHalf;
    const Vec3d bottom = center - axes.z * sideHalf;
    const double full = math::TwoPi<double>;
    const double half = math::Pi<double>;
    AddArc(top, axes.x, axes.y, capRadius, sides, 0.0, full, color, thickness);
    AddArc(bottom, axes.x, axes.y, capRadius, sides, 0.0, full, color, thickness);
    AddArc(top, axes.y, axes.z, capRadius, sides / 2, 0.0, half, color, thickness);
    AddArc(top, axes.x, axes.z, capRadius, sides / 2, 0.0, half, color, thickness);
    AddArc(bottom, axes.y, -axes.z, capRadius, sides / 2, 0.0, half, color, thickness);
    AddArc(bottom, axes.x, -axes.z, capRadius, sides / 2, 0.0, half, color, thickness);
    for (int32 line = 0; line < CapsuleSideLines; ++line) {
        const double angle = full * line / CapsuleSideLines;
        const Vec3d side = (axes.x * math::Cos(angle) + axes.y * math::Sin(angle)) * capRadius;
        AddLine(bottom + side, top + side, color, thickness);
    }
}

void ShapeLineList::AddCappedCone(const Vec3d& origin, const ShapeAxes& axes, double length,
                                  double halfAngleDegrees, Color color, float thickness) noexcept {
    const double angle =
        math::DegreesToRadians(math::Clamp(halfAngleDegrees, 0.0, MaxConeHalfAngle));
    const double rimRadius = math::Sin(angle) * length;
    const Vec3d rimCenter = origin + axes.x * (math::Cos(angle) * length);
    const double full = math::TwoPi<double>;
    for (int32 line = 0; line < ConeSideLines; ++line) {
        const double turn = full * line / ConeSideLines;
        const Vec3d side = axes.y * math::Cos(turn) + axes.z * math::Sin(turn);
        AddLine(origin, rimCenter + side * rimRadius, color, thickness);
        // 끝 구면을 가로지르는 호다. 맞은편까지 가므로 반 바퀴만 돈다.
        if (line < ConeSideLines / 2 && line % ConeArcStep == 0) {
            AddArc(origin, axes.x, side, length, ConeArcSides, -angle, angle * 2.0, color,
                   thickness);
        }
    }

    AddArc(rimCenter, axes.y, axes.z, rimRadius, ConeSideLines, 0.0, full, color, thickness);
}

} // namespace rocks
