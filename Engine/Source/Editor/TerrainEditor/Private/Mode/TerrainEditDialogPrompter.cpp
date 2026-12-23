// 도구를 쓰지 못한 까닭의 메시지 창(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainEditDialogPrompter.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks {

namespace {

constexpr TextLiteral EditBlockedTitle = Loc("TerrainEditor.Blocked.Title", "Terrain");

} // namespace

void TerrainEditDialogPrompter::ShowBlocked(const ui::Element& from,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            TerrainEditBlock block) noexcept {
    if (block == TerrainEditBlock::None) {
        return;
    }

    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper, clipboard);
    Result<void> shown = dialog
                             ? dialog.Value()->Initialize({.type = ui::AppMessageType::Ok,
                                                           .message = TerrainEditBlockText(block),
                                                           .title = Text(EditBlockedTitle)})
                             : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Show(from, {});
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The reason a terrain tool cannot be used could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
