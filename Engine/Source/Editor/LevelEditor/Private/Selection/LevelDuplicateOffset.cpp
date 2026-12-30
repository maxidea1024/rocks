#include "LevelDuplicateOffset.h"

#include "../Viewport/LevelViewportTracker.h"

#include <Core/Optional.h>

namespace rocks::editor {

Vec3d LevelDuplicateOffset(EditorViewportType type) noexcept {
    switch (type) {
    case EditorViewportType::Left:
    case EditorViewportType::Right:
        return Vec3d(LevelDuplicateStep, 0.0, LevelDuplicateStep);
    case EditorViewportType::Front:
    case EditorViewportType::Back:
        return Vec3d(0.0, LevelDuplicateStep, LevelDuplicateStep);
    case EditorViewportType::Perspective:
    case EditorViewportType::Top:
    case EditorViewportType::Bottom:
        break;
    }

    return Vec3d(LevelDuplicateStep, LevelDuplicateStep, 0.0);
}

Vec3d LevelDuplicateOffset(const LevelViewportTracker* tracker) noexcept {
    const Optional<EditorViewportCamera> camera =
        tracker != nullptr ? tracker->CurrentCamera() : Optional<EditorViewportCamera>{};
    return camera.HasValue() ? LevelDuplicateOffset(camera.Value().type)
                             : Vec3d(LevelDuplicateStep, LevelDuplicateStep, LevelDuplicateStep);
}

} // namespace rocks::editor
