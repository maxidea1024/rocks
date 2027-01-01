#include "LevelViewportFocus.h"

namespace rocks::editor {

Vec3d LevelViewportPlacementLocation(const EditorViewportCamera& camera) noexcept {
    if (!camera.IsPerspective()) {
        return camera.ortho.location;
    }

    const EditorViewportAxes axes = EditorViewportAxesOf(camera.perspective.rotation);
    return camera.perspective.location + axes.forward * LevelViewportPlacementDistance;
}

} // namespace rocks::editor
