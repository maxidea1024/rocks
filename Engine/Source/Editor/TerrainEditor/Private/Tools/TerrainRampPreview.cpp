// 경사로 도구의 그림(Docs/Design/Terrain 8.9.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRampPreview.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <EditorFramework/Rendering/SceneViewElements.h>

namespace rocks {

namespace {

constexpr uint32 RampPreviewColor = render::RenderSimpleColor(255, 255, 255);
constexpr uint32 RampPreviewSelectedColor = render::RenderSimpleColor(255, 188, 0);
constexpr double RampPreviewMinBall = 10.0;
constexpr double RampPreviewMaxBall = 500.0;

Result<void> AddRampBall(const Vec3d& center, double radius, uint32 color,
                         editor::SceneViewElements& elements) noexcept {
    constexpr int32 Segments = TerrainRampPreview::CircleSegments;
    const Vec3d axes[] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    for (int32 circle = 0; circle < 3; ++circle) {
        const Vec3d& across = axes[circle];
        const Vec3d& up = axes[(circle + 1) % 3];
        Vec3d last = center + across * radius;
        for (int32 index = 1; index <= Segments; ++index) {
            const double angle = math::TwoPi<double> * index / Segments;
            const Vec3d next =
                center + across * (radius * math::Cos(angle)) + up * (radius * math::Sin(angle));
            if (auto added =
                    elements.AddLine(render::RenderDepthGroup::Foreground, {last, next, color});
                !added) {
                return added;
            }

            last = next;
        }
    }

    return Result<void>::Success();
}

// 선과 빈 칸이 번갈아 나온다. 선으로 시작한다.
Result<void> AddRampDashes(const Vec3d& from, const Vec3d& to,
                           editor::SceneViewElements& elements) noexcept {
    const Vec3d along = to - from;
    const double length = along.Length();
    if (!(length > 0.0)) {
        return Result<void>::Success();
    }

    const double dash =
        math::Max(TerrainRampPreview::DashLength, length / (2.0 * TerrainRampPreview::MaxDashes));
    for (int32 index = 0; index < TerrainRampPreview::MaxDashes; ++index) {
        const double start = 2.0 * index * dash;
        if (start >= length) {
            break;
        }

        const double end = math::Min(start + dash, length);
        if (auto added = elements.AddLine(
                render::RenderDepthGroup::Foreground,
                {from + along * (start / length), from + along * (end / length), RampPreviewColor});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// isOccludedToo면 장면에 가려지는 실선도 긋는다.
Result<void> AddRampEdge(const Vec3d& from, const Vec3d& to, bool isOccludedToo,
                         editor::SceneViewElements& elements) noexcept {
    auto added = AddRampDashes(from, to, elements);
    if (added && isOccludedToo) {
        added = elements.AddLine(render::RenderDepthGroup::World, {from, to, RampPreviewColor});
    }

    return added;
}

} // namespace

double TerrainRampPreview::BallRadius(const Transform& frame, Span<const Vec3d> points,
                                      double width) noexcept {
    double size = width / 4.0;
    if (points.Size() > 1) {
        const Vec3d apart = frame.TransformPoint(points[1]) - frame.TransformPoint(points[0]);
        size = math::Min(size, apart.Length() / 2.0);
    }

    return math::Clamp(size, RampPreviewMinBall, RampPreviewMaxBall) / 2.0;
}

double TerrainRampPreview::HalfWidth(const Transform& frame, double width) noexcept {
    const double spacing = math::Abs(frame.scale.x);
    return spacing > 0.0 ? 0.5 * width / spacing : 0.0;
}

Result<void> TerrainRampPreview::Append(const Desc& desc,
                                        editor::SceneViewElements& elements) noexcept {
    const Span<const Vec3d> points = desc.points;
    const double radius = BallRadius(desc.frame, points, desc.width);
    for (usize index = 0; index < points.Size(); ++index) {
        const bool isSelected = static_cast<int32>(index) == desc.selected;
        if (auto added =
                AddRampBall(desc.frame.TransformPoint(points[index]), radius,
                            isSelected ? RampPreviewSelectedColor : RampPreviewColor, elements);
            !added) {
            return added;
        }
    }

    if (points.Size() < 2) {
        return Result<void>::Success();
    }

    const Vec2d along(points[1].x - points[0].x, points[1].y - points[0].y);
    const double length = along.Length();
    if (!(length > 0.0)) {
        return Result<void>::Success();
    }

    const double half = HalfWidth(desc.frame, desc.width);
    const Vec3d outer = Vec3d(along.y / length, -along.x / length, 0.0) * half;
    const Vec3d inner = outer * (1.0 - desc.sideFalloff);
    const auto at = [&](usize point, const Vec3d& side) noexcept {
        return desc.frame.TransformPoint(points[point] + side);
    };
    auto added = AddRampEdge(at(0, -outer), at(1, -outer), false, elements);
    if (added) {
        added = AddRampEdge(at(0, outer), at(1, outer), false, elements);
    }

    if (added) {
        added = AddRampEdge(at(0, -inner), at(1, -inner), true, elements);
    }

    if (added) {
        added = AddRampEdge(at(0, inner), at(1, inner), true, elements);
    }

    if (added) {
        added = AddRampEdge(at(0, -inner), at(0, inner), true, elements);
    }

    if (added) {
        added = AddRampEdge(at(1, -inner), at(1, inner), true, elements);
    }

    return added;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
