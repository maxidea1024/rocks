#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantPointPicking.h"

#include <Core/Algorithms.h>
#include <Core/Math/Vector3.h>
#include <EditorViewport/EditorViewportProjection.h>

namespace rocks::plant {

Result<usize> PickPlantPoints(Span<const PlantPreviewLine> lines,
                              const editor::EditorViewportProjection& projection, usize limit,
                              Array<PlantPickedPoint>& points) noexcept {
    points.Clear();
    if (auto sized = points.TryReserve(limit < lines.Size() ? limit + 1 : lines.Size()); !sized) {
        return Result<usize>::Failure(sized.Error());
    }

    // 가장 먼 것이 맨 위인 heap이다.
    const auto isNearer = [](const PlantPickedPoint& a, const PlantPickedPoint& b) noexcept {
        return a.distance < b.distance;
    };
    const IntVec2 size = projection.PixelSize();
    usize inView = 0;
    for (usize line = 0; line < lines.Size(); ++line) {
        const Vec3d point(lines[line].end);
        const Optional<Vec2d> pixel = projection.WorldToPixel(point);
        if (!pixel.HasValue() || pixel->x < 0.0 || pixel->y < 0.0 ||
            pixel->x >= static_cast<double>(size.x) || pixel->y >= static_cast<double>(size.y)) {
            continue;
        }

        ++inView;
        const Vec3d away = point - projection.ViewLocation();
        const double distance = Dot(away, away);
        if (limit == 0 || (points.Size() == limit && distance >= points[0].distance)) {
            continue;
        }

        if (points.Size() == limit) {
            algo::PopHeap(points.View(), isNearer);
            (void)points.TryPopBack();
        }

        if (auto added = points.TryPushBack(
                {.line = static_cast<uint32>(line), .pixel = *pixel, .distance = distance});
            !added) {
            return Result<usize>::Failure(added.Error());
        }

        algo::PushHeap(points.View(), isNearer);
    }

    algo::Sort(points.View(), [](const PlantPickedPoint& a, const PlantPickedPoint& b) noexcept {
        return a.line < b.line;
    });
    return Result<usize>::Success(inView);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
