// 고른 식생 볼륨의 타일 경계(Docs/Design/Foliage 13.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>
#include <World/Primitives/ShapeLineList.h>

namespace rocks {

namespace {

constexpr float FoliageTileLineThickness = 2.0f;
constexpr int32 FoliageBoxCorners = 8;

// 한 축에서 타일의 줄이다.
struct FoliageTileLines {
    // 첫 경계의 자리(cm)다.
    double first = 0.0;
    // 타일의 수다. 1 이상이다.
    double count = 0.0;
};

FoliageTileLines LinesOver(double min, double max, double tileSize) noexcept {
    const double from = math::Floor(min / tileSize);
    return {from * tileSize, math::Max(math::Ceil(max / tileSize) - from, 1.0)};
}

} // namespace

void FoliageVolumeBox::AppendEditorSelectionLines(ShapeLineList& lines) const noexcept {
    if (shownTileSize_ <= 0.0f) {
        return;
    }

    const Mat4d toWorld = WorldMatrix();
    const Vec3d extent = UnscaledBoxExtent();
    Vec3d min = toWorld.TransformPoint(extent);
    Vec3d max = min;
    for (int32 corner = 1; corner < FoliageBoxCorners; ++corner) {
        const Vec3d point = toWorld.TransformPoint(Vec3d((corner & 1) != 0 ? -extent.x : extent.x,
                                                         (corner & 2) != 0 ? -extent.y : extent.y,
                                                         (corner & 4) != 0 ? -extent.z : extent.z));
        min =
            Vec3d(math::Min(min.x, point.x), math::Min(min.y, point.y), math::Min(min.z, point.z));
        max =
            Vec3d(math::Max(max.x, point.x), math::Max(max.y, point.y), math::Max(max.z, point.z));
    }

    const double size = static_cast<double>(shownTileSize_);
    const FoliageTileLines x = LinesOver(min.x, max.x, size);
    const FoliageTileLines y = LinesOver(min.y, max.y, size);
    const double height = (min.z + max.z) * 0.5;
    const Vec3d far(x.first + x.count * size, y.first + y.count * size, height);
    // 너무 많으면 처음과 마지막 경계만 긋는다.
    const bool isOutline = x.count * y.count > MaxShownTiles;
    const auto add = [&lines](const Vec3d& start, const Vec3d& end) noexcept {
        lines.Add({.start = start,
                   .end = end,
                   .color = Color::Yellow(),
                   .thickness = FoliageTileLineThickness,
                   .isForeground = true});
    };
    for (double line = 0.0; line <= x.count; line += isOutline ? x.count : 1.0) {
        const double at = x.first + line * size;
        add(Vec3d(at, y.first, height), Vec3d(at, far.y, height));
    }

    for (double line = 0.0; line <= y.count; line += isOutline ? y.count : 1.0) {
        const double at = y.first + line * size;
        add(Vec3d(x.first, at, height), Vec3d(far.x, at, height));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
