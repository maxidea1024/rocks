#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditCloseQuestion.h"

#include "../EditorMeshLog.h"
#include "../MeshAssetName.h"
#include "../MeshDialog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace mesh_edit_close_question_file {

constexpr TextLiteral ApplyMeshEditsText =
    Loc("MeshEditor.Extensions.ApplyBeforeClose",
        "Would you like to apply the mesh edits to {Name}?\n\n(No will lose all changes!)");

} // namespace mesh_edit_close_question_file

using namespace mesh_edit_close_question_file;

MeshEditCloseQuestion::MeshEditCloseQuestion(Allocator& allocator, MeshEditorExtensions& extensions,
                                             EditorAssetSession* assets, ObjectHandle mesh,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), extensions_(&extensions), assets_(assets), mesh_(mesh),
      shaper_(Move(shaper)) {
}

Result<void> MeshEditCloseQuestion::Ask(const ui::Element& from, Reply&& reply) noexcept {
    if (extensions_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (reply_.IsBound() || (dialog_ && dialog_->IsOpen())) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!extensions_->HasUnapplied()) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    if (assets_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String name(allocator_);
    if (auto named = MeshAssetName(*assets_, mesh_, name); !named) {
        return named;
    }

    Text message = Text::Format(ApplyMeshEditsText, {{"Name", Text::FromValue(name.View())}});
    auto answered =
        Answer::CreateLambda([weak = WeakFromThis()](ui::AppReturnType answer) noexcept {
            if (const SharedPtr<MeshEditCloseQuestion> question = weak.Lock()) {
                question->Take(answer);
            }
        });
    if (hook_.IsBound()) {
        reply_ = Move(reply);
        hook_.Execute(message, Move(answered));
        return Result<void>::Success();
    }

    auto dialog =
        SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, ui::Platform{});
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto opened = dialog.Value()->Initialize(
        {.type = ui::AppMessageType::YesNoCancel, .message = Move(message)});
    if (opened) {
        opened = dialog.Value()->Show(from, Move(answered));
    }

    if (!opened) {
        return opened;
    }

    reply_ = Move(reply);
    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void MeshEditCloseQuestion::Take(ui::AppReturnType answer) noexcept {
    if (extensions_ == nullptr || !reply_.IsBound()) {
        return;
    }

    dialog_.Reset();
    bool close = answer == ui::AppReturnType::No;
    if (answer == ui::AppReturnType::Yes) {
        const Result<void> applied = extensions_->ApplyBeforeClose();
        close = applied.IsOk();
        if (!close) {
            Log::Warning(LogEditorMesh,
                         "The window stays open because the mesh edits could not be applied "
                         "({Error})",
                         ErrorCodeName(applied.Error()));
        }
    }

    // 답을 받은 셸이 다시 물을 수 있으므로 비운 뒤 부른다.
    Reply reply = Move(reply_);
    reply_ = {};
    reply.Execute(close);
}

void MeshEditCloseQuestion::Release() noexcept {
    extensions_ = nullptr;
    assets_ = nullptr;
    reply_ = {};
    hook_ = {};
    CloseMeshDialog(dialog_);
}

void MeshEditCloseQuestion::SetHook(Hook&& hook) noexcept {
    hook_ = Move(hook);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
