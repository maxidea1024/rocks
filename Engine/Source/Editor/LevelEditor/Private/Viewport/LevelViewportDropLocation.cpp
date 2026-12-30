#include "LevelViewportDropLocation.h"

#include "LevelViewportFocus.h"

#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportViewFill.h>

namespace rocks::editor {

Vec3d LevelViewportDropLocation(const EditorViewportCamera& camera, IntVec2 viewSize, IntVec2 pixel,
                                const Optional<float>& depth) noexcept {
    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(camera, viewSize);
    if (!projection.HasValue()) {
        return LevelViewportPlacementLocation(camera);
    }

    // 깊이는 픽셀 가운데에서 잰 값이다.
    const Ray<double> ray = projection.Value().PixelToRay(
        Vec2d(static_cast<double>(pixel.x) + 0.5, static_cast<double>(pixel.y) + 0.5));
    if (projection.Value().IsPerspective()) {
        // 깊이는 앞 방향 거리라 광선 길이로 바꾼다. 화각이 180도보다 작아 내적은 0보다 크다.
        const double length = depth.HasValue()
                                  ? static_cast<double>(depth.Value()) /
                                        Dot(ray.direction, projection.Value().Axes().forward)
                                  : LevelViewportBackgroundDropDistance;
        return ray.origin + ray.direction * length;
    }

    // 직교 광선은 카메라 뒤 깊이 반 범위에서 시작하고 깊이도 거기서 잰다(view 채우기와 같다).
    const double length =
        depth.HasValue() ? static_cast<double>(depth.Value()) : EditorViewportOrthoDepthHalfRange;
    return ray.origin + ray.direction * length;
}

} // namespace rocks::editor
