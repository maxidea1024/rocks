#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDialog.h"

#include "EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

Result<SharedPtr<ui::MessageDialog>> OpenMeshDialog(Allocator& allocator, MeshDialogArgs&& args,
                                                    MeshDialogReply&& reply) noexcept {
    using DialogResult = Result<SharedPtr<ui::MessageDialog>>;
    if (!args.shaper) {
        return DialogResult::Failure(ErrorCode::NotReady);
    }

    auto dialog =
        SharedPtr<ui::MessageDialog>::TryMake(allocator, allocator, args.shaper, args.platform);
    if (!dialog) {
        return DialogResult::Failure(dialog.Error());
    }

    auto ready = dialog.Value()->Initialize({.type = args.type, .message = Move(args.message)});
    if (!ready) {
        return DialogResult::Failure(ready.Error());
    }

    // Delegate를 품은 람다는 인라인 저장소보다 커서 allocator에 둔다.
    auto answered = ui::MessageDialog::ResultCallback::TryCreateLambda(
        allocator, [reply = Move(reply)](ui::AppReturnType result) mutable noexcept {
            if (reply.IsBound()) {
                reply.Execute(result == ui::AppReturnType::Yes || result == ui::AppReturnType::Ok);
            }
        });
    if (!answered) {
        return DialogResult::Failure(answered.Error());
    }

    if (auto shown = dialog.Value()->Show(args.from, Move(answered.Value())); !shown) {
        return DialogResult::Failure(shown.Error());
    }

    return DialogResult::Success(Move(dialog.Value()));
}

void CloseMeshDialog(SharedPtr<ui::MessageDialog>& dialog) noexcept {
    const SharedPtr<ui::MessageDialog> open = Move(dialog);
    dialog.Reset();
    if (!open || !open->IsOpen()) {
        return;
    }

    if (auto closed = open->Close(); !closed) {
        Log::Warning(LogEditorMesh, "Could not close the open question: {Error}",
                     ErrorCodeName(closed.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
