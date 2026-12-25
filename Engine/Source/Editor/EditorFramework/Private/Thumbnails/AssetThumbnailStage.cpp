#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

void AssetThumbnailStage::TakeOff(Span<const ObjectHandle> actors) noexcept {
    Stop();
    World& world = GetWorld();
    for (const ObjectHandle actor : actors) {
        auto destroyed = world.DestroyActor(actor);
        const bool isGone = !destroyed && (destroyed.Error() == ErrorCode::StaleHandle ||
                                           destroyed.Error() == ErrorCode::Destroyed);
        if (!destroyed && !isGone) {
            Log::Warning(LogEditorFramework,
                         "A thumbnail actor could not be taken off the stage ({Error})",
                         ErrorCodeName(destroyed.Error()));
        }
    }

    if (auto settled = world.Settle(); !settled) {
        Log::Warning(LogEditorFramework,
                     "The thumbnail stage could not be cleared ({Error}); the next thumbnail may "
                     "show the last asset",
                     ErrorCodeName(settled.Error()));
    }
}

} // namespace rocks::editor
