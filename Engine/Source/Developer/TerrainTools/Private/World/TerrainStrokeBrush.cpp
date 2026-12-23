// 붓 종류마다의 값(Docs/Design/Terrain 8.9.4절 — UE LandscapeEdModeBrushes.cpp:576–676·1187–1662).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainStrokeValues.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>

namespace rocks {

namespace {

bool StrokeBrushIsFinite(const Vec2d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y);
}

// 자리 하나의 component 붓이다.
struct StrokeBrushCells {
    // 붓의 칸(지형 밖도 든다)과 그 가운데 지형의 칸 범위 안인 것이다.
    IntRect keys;
    IntRect inside;
};

StrokeBrushCells StrokeBrushCellsAt(const Vec2d& position, int32 size,
                                    const TerrainBrushSpace& space) noexcept {
    StrokeBrushCells cells;
    cells.keys = TerrainComponentBrushKeys(position, space.quads, size);
    // extent의 네 끝은 칸의 경계다.
    const IntVec2 first(space.extent.min.x / space.quads, space.extent.min.y / space.quads);
    const IntVec2 end((space.extent.max.x - 1) / space.quads,
                      (space.extent.max.y - 1) / space.quads);
    cells.inside.min =
        IntVec2(math::Max(cells.keys.min.x, first.x), math::Max(cells.keys.min.y, first.y));
    cells.inside.max =
        IntVec2(math::Min(cells.keys.max.x, end.x), math::Min(cells.keys.max.y, end.y));
    if (cells.inside.IsEmpty()) {
        cells.inside = IntRect{};
    }

    return cells;
}

} // namespace

Result<void> TerrainStrokeBrush::Evaluate(const TerrainCircleBrush& circle,
                                          Span<const TerrainBrushPosition> positions,
                                          const TerrainBrushSpace& space,
                                          TerrainBrushValues& out) const noexcept {
    if (kind == TerrainBrushKind::Circle) {
        return circle.Evaluate(positions, space.extent, out);
    }

    for (const TerrainBrushPosition& entry : positions) {
        if (!StrokeBrushIsFinite(entry.position)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (kind == TerrainBrushKind::Region) {
        if (!region) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto frame = TerrainRegionFrame::Of(*region, space);
        return frame ? frame.Value().Evaluate(smoothsRegion, circle.falloff, space.extent, out)
                     : Result<void>::Failure(frame.Error());
    }

    if (kind == TerrainBrushKind::Component) {
        return EvaluateComponents(positions, space, out);
    }

    if (!image) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return positions.IsEmpty() ? out.Reset(IntRect{})
                               : EvaluateImage(circle, positions[positions.Size() - 1], space, out);
}

Result<TerrainImagePlacement>
TerrainStrokeBrush::PlaceImage(const Vec2d& center, double radius,
                               const TerrainBrushSpace& space) const noexcept {
    using PlaceResult = Result<TerrainImagePlacement>;
    const double spacing = space.VertexSpacing();
    const bool isValid = UsesImage(kind) && image && imageValues.IsValid() &&
                         math::IsFinite(strokeAngle) && StrokeBrushIsFinite(center) &&
                         math::IsFinite(radius) && radius > 0.0 && spacing > 0.0;
    if (!isValid) {
        return PlaceResult::Failure(ErrorCode::InvalidArgument);
    }

    const double rotation = math::DegreesToRadians(static_cast<double>(imageValues.rotation));
    if (kind == TerrainBrushKind::Alpha) {
        return PlaceResult::Success(TerrainImagePlacement::Stamp(
            image->Size(), center, radius, imageValues.followsStroke ? strokeAngle : rotation));
    }

    if (!imageValues.usesWorldSpace) {
        const Vec2d pan(static_cast<double>(imageValues.panU),
                        static_cast<double>(imageValues.panV));
        return PlaceResult::Success(TerrainImagePlacement::Tiled(
            image->Size(), center, static_cast<double>(imageValues.scale), rotation, pan));
    }

    auto origin = space.toWorld.TryInverseTransformPoint(
        Vec3d(imageValues.origin.x, imageValues.origin.y, space.toWorld.translation.z));
    if (!origin) {
        return PlaceResult::Failure(origin.Error());
    }

    const Vec2d start(origin.Value().x, origin.Value().y);
    if (!StrokeBrushIsFinite(start)) {
        return PlaceResult::Failure(ErrorCode::InvalidArgument);
    }

    return PlaceResult::Success(TerrainImagePlacement::TiledFrom(
        image->Size(), center, start, static_cast<double>(imageValues.repeatSize) / spacing,
        math::DegreesToRadians(static_cast<double>(imageValues.worldRotation)),
        imageValues.centersOnOrigin));
}

Result<void> TerrainStrokeBrush::EvaluateImage(const TerrainCircleBrush& circle,
                                               const TerrainBrushPosition& last,
                                               const TerrainBrushSpace& space,
                                               TerrainBrushValues& out) const noexcept {
    auto placed = PlaceImage(last.position, static_cast<double>(circle.radius), space);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    // Alpha의 그림은 바깥 원 안에 있으므로 원의 사각형이면 된다. 값은 그림이 정한다.
    TerrainCircleBrush area = circle;
    area.shape = TerrainBrushShape::Smooth;
    const bool isStamp = kind == TerrainBrushKind::Alpha;
    if (isStamp) {
        area.falloff = 0.0f;
    }

    if (auto evaluated =
            area.Evaluate(Span<const TerrainBrushPosition>(&last, 1), space.extent, out);
        !evaluated || out.IsEmpty()) {
        return evaluated;
    }

    const TerrainImagePlacement& placement = placed.Value();
    float* value = out.values.Data();
    for (int32 y = out.bounds.min.y; y < out.bounds.max.y; ++y) {
        for (int32 x = out.bounds.min.x; x < out.bounds.max.x; ++x, ++value) {
            const Vec2d texel =
                placement.TexelAt(Vec2d(static_cast<double>(x), static_cast<double>(y)));
            const float sampled = placement.Covers(texel) ? image->Sample(texel) : 0.0f;
            *value = isStamp ? sampled : *value * sampled;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainStrokeBrush::EvaluateComponents(Span<const TerrainBrushPosition> positions,
                                                    const TerrainBrushSpace& space,
                                                    TerrainBrushValues& out) const noexcept {
    if (componentSize < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    IntRect covered;
    for (const TerrainBrushPosition& entry : positions) {
        covered = TerrainStrokeValues::Unite(
            covered, StrokeBrushCellsAt(entry.position, componentSize, space).inside);
    }

    // 칸의 범위를 정점의 범위로 바꾼다.
    const int32 quads = space.quads;
    const IntRect vertices =
        covered.IsEmpty() ? IntRect{}
                          : IntRect(IntVec2(covered.min.x * quads, covered.min.y * quads),
                                    IntVec2(covered.max.x * quads + 1, covered.max.y * quads + 1));
    if (auto reset = out.Reset(vertices); !reset || covered.IsEmpty()) {
        return reset;
    }

    IntRect previous;
    for (const TerrainBrushPosition& entry : positions) {
        const StrokeBrushCells cells = StrokeBrushCellsAt(entry.position, componentSize, space);
        // 한 칸 안에서 움직인 자리들은 한 번이면 된다.
        if (cells.keys == previous) {
            continue;
        }

        previous = cells.keys;
        for (int32 row = cells.inside.min.y; row < cells.inside.max.y; ++row) {
            for (int32 column = cells.inside.min.x; column < cells.inside.max.x; ++column) {
                if (space.info->FindComponent(IntVec2(column, row)).IsNull()) {
                    continue;
                }

                // 붓 사각형의 바깥 정점 줄은 이웃 component의 것이기도 하다.
                const bool trims = !includesBorder;
                const int32 lowX = trims && column == cells.keys.min.x ? 1 : 0;
                const int32 lowY = trims && row == cells.keys.min.y ? 1 : 0;
                const int32 highX = trims && column + 1 == cells.keys.max.x ? quads - 1 : quads;
                const int32 highY = trims && row + 1 == cells.keys.max.y ? quads - 1 : quads;
                for (int32 y = lowY; y <= highY; ++y) {
                    for (int32 x = lowX; x <= highX; ++x) {
                        out.values[out.IndexOf(column * quads + x, row * quads + y)] = 1.0f;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
