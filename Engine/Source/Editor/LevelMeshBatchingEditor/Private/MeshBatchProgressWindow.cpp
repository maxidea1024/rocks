#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchProgressWindow.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ProgressTitleText =
    Loc("LevelMeshBatchingEditor.Progress.Title", "Batching Meshes");
constexpr TextLiteral ProgressItemText =
    Loc("LevelMeshBatchingEditor.Progress.Item", "Batching {Name}");

} // namespace

MeshBatchProgressWindow::MeshBatchProgressWindow(usize total) noexcept
    : progress_(Text(ProgressTitleText), total, 0, warned_) {
}

bool MeshBatchProgressWindow::Enter(StringView name) noexcept {
    if (progress_.IsCancellationRequested()) {
        progress_.MarkCancelled();
        return false;
    }

    if (progress_.IsShown()) {
        progress_.EnterItem(Text::Format(ProgressItemText, {{"Name", Text::FromValue(name)}}));
    }

    return true;
}

void MeshBatchProgressWindow::Leave() noexcept {
    progress_.FinishItem();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
