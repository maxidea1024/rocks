#include <UiCore/Rendering/ContentRevision.h>

#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

bool DrawsChangedContent(const UiRenderer& renderer, const DrawBatch& batch, uint64 seen,
                         bool materialsChanged) noexcept {
    const bool texturesChanged = renderer.TextureContentRevision() != seen;
    if (!texturesChanged && !materialsChanged) {
        return false;
    }

    for (const DrawCommand& command : batch.Commands()) {
        if (!command.material.IsNull() &&
            (materialsChanged || renderer.MaterialContentRevision(command.material) > seen)) {
            return true;
        }

        if (!command.resource.IsNull() &&
            renderer.TextureContentRevision(command.resource) > seen) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::ui
