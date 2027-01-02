#include <EditorViewport/EditorViewportSnap.h>

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

double SnapToIncrement(double value, double increment) noexcept {
    if (!math::IsFinite(value)) {
        return 0.0;
    }

    if (!(increment > 0.0) || !math::IsFinite(increment)) {
        return value;
    }

    const double magnitude = math::Abs(value);
    double steps = math::Floor(magnitude / increment);
    if (magnitude - steps * increment > increment * 0.5) {
        steps += 1.0;
    }

    return value < 0.0 ? -steps * increment : steps * increment;
}

Vec3d SnapToIncrement(const Vec3d& value, double increment) noexcept {
    return Vec3d(SnapToIncrement(value.x, increment), SnapToIncrement(value.y, increment),
                 SnapToIncrement(value.z, increment));
}

double SnapToGrid(double value, double grid) noexcept {
    if (!(grid > 0.0) || !math::IsFinite(grid) || !math::IsFinite(value)) {
        return value;
    }

    return math::Floor((value + grid * 0.5) / grid) * grid;
}

Vec3d SnapToGrid(const Vec3d& value, double grid) noexcept {
    return Vec3d(SnapToGrid(value.x, grid), SnapToGrid(value.y, grid), SnapToGrid(value.z, grid));
}

double SnapScaleChange(double change, double grid) noexcept {
    const double snapped = SnapToIncrement(change, grid);
    return grid > 1.0 && math::Abs(snapped) > 1.0 ? snapped - 1.0 : snapped;
}

} // namespace rocks::editor
