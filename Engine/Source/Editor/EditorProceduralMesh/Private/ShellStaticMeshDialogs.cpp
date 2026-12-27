#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ShellStaticMeshDialogs.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

ShellStaticMeshDialogs::ShellStaticMeshDialogs(Allocator& allocator, ShellAssetBrowsing& browsing,
                                               SharedPtr<ui::TextShaper> shaper,
                                               const ui::Platform& platform) noexcept
    : allocator_(allocator), browsing_(browsing), shaper_(Move(shaper)), platform_(platform) {
}

Result<void> ShellStaticMeshDialogs::AskPath(const ui::Element& from,
                                             const ShellPathDialogArgs& args,
                                             PathDialogCallback&& done) noexcept {
    return browsing_.OpenPathDialog(from, args, Move(done));
}

Result<void> ShellStaticMeshDialogs::ShowError(const ui::Element& from, Text&& message) noexcept {
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto ready = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                                 .type = ui::AppMessageType::Ok,
                                                 .message = Move(message)});
        !ready) {
        return ready;
    }

    // 열린 동안은 창이 대화 상자를 쥔다.
    return dialog.Value()->Show(from, {});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
