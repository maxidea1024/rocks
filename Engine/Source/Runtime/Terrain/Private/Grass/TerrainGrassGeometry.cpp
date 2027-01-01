#include "TerrainGrassGeometry.h"
#include "TerrainGrassEntry.h"
#include "TerrainGrassPatch.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

IntVec2 GrassSectionAt(const TerrainGrassLayout& layout, usize index) noexcept {
    const int32 at = static_cast<int32>(index);
    return {at % layout.sectionsPerSide, at / layout.sectionsPerSide};
}

Vec3d GrassOrigin(const TerrainGrassEntry& entry, const Vec3d& scale) noexcept {
    return Vec3d(scale.x * entry.key.x * entry.sizeQuads, scale.y * entry.key.y * entry.sizeQuads,
                 0.0);
}

Box<double> GrassBox(const TerrainGrassEntry& entry, const Vec3d& scale, int32 perSide,
                     IntVec2 at) noexcept {
    const Vec3d origin = GrassOrigin(entry, scale);
    const double stepX = scale.x * entry.sizeQuads / perSide;
    const double stepY = scale.y * entry.sizeQuads / perSide;
    // scale이 음수면 축이 뒤집힌다.
    const Vec3d first(origin.x + stepX * at.x, origin.y + stepY * at.y, scale.z * entry.minHeight);
    const Vec3d last(first.x + stepX, first.y + stepY, scale.z * entry.maxHeight);
    Box<double> box;
    box.min =
        Vec3d(math::Min(first.x, last.x), math::Min(first.y, last.y), math::Min(first.z, last.z));
    box.max =
        Vec3d(math::Max(first.x, last.x), math::Max(first.y, last.y), math::Max(first.z, last.z));
    return box;
}

Box<double> GrassSectionBox(const TerrainGrassEntry& entry, const TerrainGrassPatch& patch,
                            usize section) noexcept {
    return GrassBox(entry, patch.scale, patch.layout.sectionsPerSide,
                    GrassSectionAt(patch.layout, section));
}

double GrassDistance(const Box<double>& box, Span<const Vec3d> views) noexcept {
    double nearest = NumericLimits<double>::Max();
    for (const Vec3d& view : views) {
        const Vec3d closest(math::Clamp(view.x, box.min.x, box.max.x),
                            math::Clamp(view.y, box.min.y, box.max.y),
                            math::Clamp(view.z, box.min.z, box.max.z));
        nearest = math::Min(nearest, (view - closest).Length());
    }

    return nearest;
}

} // namespace rocks
