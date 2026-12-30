// 붓 그림의 자리(Docs/Design/Terrain 8.9.4절 — UE LandscapeEdModeBrushes.cpp:1265–1300, 1430–1560).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainImagePlacement.h>

namespace rocks {

namespace {

constexpr double PlacementHalf = 0.5;
constexpr double PlacementSquareRoot2 = 1.4142135623730951;

// angle만큼 돌리고 texelsPerVertex를 곱하는 식의 두 축이다.
struct PlacementAxes {
    PlacementAxes(double angle, double texelsPerVertex) noexcept
        : x(math::Cos(angle) * texelsPerVertex, math::Sin(angle) * texelsPerVertex),
          y(-math::Sin(angle) * texelsPerVertex, math::Cos(angle) * texelsPerVertex) {
    }

    Vec2d Apply(const Vec2d& offset) const noexcept {
        return x * offset.x + y * offset.y;
    }

    Vec2d x;
    Vec2d y;
};

Vec2d PlacementSize(IntVec2 size) noexcept {
    return Vec2d(static_cast<double>(size.x), static_cast<double>(size.y));
}

TerrainImagePlacement PlacementRepeating(IntVec2 size, const Vec2d& center,
                                         const PlacementAxes& axes, const Vec2d& texel) noexcept {
    TerrainImagePlacement placed;
    placed.size = size;
    placed.center = center;
    // 가운데의 texel을 작게 두면 원점이 멀어도 화면 표시의 float에 자릿수가 남는다.
    placed.texel = Vec2d(TerrainImagePlacement::Wrap(texel.x, size.x),
                         TerrainImagePlacement::Wrap(texel.y, size.y));
    placed.axisX = axes.x;
    placed.axisY = axes.y;
    placed.repeats = true;
    return placed;
}

} // namespace

double TerrainImagePlacement::Wrap(double texel, int32 size) noexcept {
    const double length = static_cast<double>(size);
    double wrapped = math::Fmod(texel, length);
    if (wrapped < 0.0) {
        wrapped += length;
    }

    // 아주 작은 음수에 길이를 더하면 길이와 같아진다.
    return wrapped < length ? wrapped : 0.0;
}

TerrainImagePlacement TerrainImagePlacement::Stamp(IntVec2 size, const Vec2d& center, double radius,
                                                   double angle) noexcept {
    const double side = PlacementSquareRoot2 * radius;
    const PlacementAxes axes(angle, static_cast<double>(math::Max(size.x, size.y)) / side);
    TerrainImagePlacement placed;
    placed.size = size;
    placed.center = center;
    placed.texel = PlacementSize(size) * PlacementHalf;
    placed.axisX = axes.x;
    placed.axisY = axes.y;
    return placed;
}

TerrainImagePlacement TerrainImagePlacement::Tiled(IntVec2 size, const Vec2d& center,
                                                   double verticesPerTexel, double angle,
                                                   const Vec2d& pan) noexcept {
    const PlacementAxes axes(angle, 1.0 / verticesPerTexel);
    const PlacementAxes turn(angle, 1.0);
    const Vec2d shift(static_cast<double>(size.x) * pan.x, static_cast<double>(size.y) * pan.y);
    return PlacementRepeating(size, center, axes, axes.Apply(center) + turn.Apply(shift));
}

TerrainImagePlacement TerrainImagePlacement::TiledFrom(IntVec2 size, const Vec2d& center,
                                                       const Vec2d& origin, double repeatVertices,
                                                       double angle,
                                                       bool centersOnOrigin) noexcept {
    const PlacementAxes axes(-angle, static_cast<double>(size.y) / repeatVertices);
    const Vec2d start = centersOnOrigin ? PlacementSize(size) * PlacementHalf : Vec2d{};
    return PlacementRepeating(size, center, axes, axes.Apply(center - origin) + start);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
