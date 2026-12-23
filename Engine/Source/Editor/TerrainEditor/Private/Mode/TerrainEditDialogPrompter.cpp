// 도구를 쓰지 못한 까닭의 메시지 창(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainEditDialogPrompter.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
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

void TerrainEditDialogPrompter::AskImportSize(const ui::Element& from,
                                              const SharedPtr<ui::TextShaper>& shaper,
                                              const TerrainFileSize& file,
                                              const TerrainFileSize& terrain,
                                              Delegate<void()>&& accept) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper, clipboard);
    Result<void> shown =
        dialog ? dialog.Value()->Initialize({.type = ui::AppMessageType::OkCancel,
                                             .message = TerrainImportSizeQuestion(file, terrain),
                                             .title = Text(EditBlockedTitle)})
               : Result<void>::Failure(dialog.Error());
    // 창은 이 객체보다 오래 남을 수 있다.
    auto kept = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(accept));
    if (shown && !kept) {
        shown = Result<void>::Failure(kept.Error());
    }

    if (shown) {
        const auto answered = [call = Move(kept.Value())](ui::AppReturnType answer) noexcept {
            if (answer == ui::AppReturnType::Ok) {
                call->ExecuteIfBound();
            }
        };
        shown =
            dialog.Value()->Show(from, ui::MessageDialog::ResultCallback::CreateLambda(answered));
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "The question about the size of the heightmap could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
