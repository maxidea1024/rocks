#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorQuestion.h"

#include <Core/Move.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Element.h>

namespace rocks::editor {

struct EditorQuestion::Pending {
    SharedPtr<ui::MessageDialog> dialog;
    Answer answer;
};

EditorQuestion::EditorQuestion(Allocator& allocator) noexcept : allocator_(allocator) {
}

EditorQuestion::~EditorQuestion() noexcept {
    Cancel();
}

bool EditorQuestion::IsOpen() const noexcept {
    return pending_ && pending_->dialog && pending_->dialog->IsOpen();
}

void EditorQuestion::Cancel() noexcept {
    // 닫는 동안 오는 통지가 이 객체로 돌아오지 않게 먼저 뗀다.
    const SharedPtr<Pending> closing = Move(pending_);
    pending_.Reset();
    if (!closing) {
        return;
    }

    closing->answer = {};
    const SharedPtr<ui::MessageDialog> dialog = Move(closing->dialog);
    if (dialog && dialog->IsOpen()) {
        // 닫지 못한 까닭은 대화상자가 남긴다.
        (void)dialog->Close();
    }
}

Result<void> EditorQuestion::Open(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                                  Args&& args, Answer&& answer) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pending = SharedPtr<Pending>::TryMake(allocator_);
    if (!pending) {
        return Result<void>::Failure(pending.Error());
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper,
        ui::Platform{.writeClipboardText = &platform::WriteClipboardText});
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto ready = dialog.Value()->Initialize({.category = args.category,
                                                 .type = args.type,
                                                 .message = Move(args.message),
                                                 .title = Move(args.title)});
        !ready) {
        return ready;
    }

    const WeakPtr<Pending> weak(pending.Value());
    if (auto shown = dialog.Value()->Show(from, ui::MessageDialog::ResultCallback::CreateLambda(
                                                    [weak](ui::AppReturnType result) noexcept {
                                                        const SharedPtr<Pending> closed =
                                                            weak.Lock();
                                                        if (!closed) {
                                                            return;
                                                        }

                                                        // 답이 다음 물음을 열 수 있으므로 비운 뒤
                                                        // 부른다.
                                                        Answer reply = Move(closed->answer);
                                                        closed->answer = {};
                                                        closed->dialog.Reset();
                                                        reply.ExecuteIfBound(result);
                                                    }));
        !shown) {
        return shown;
    }

    pending.Value()->dialog = Move(dialog.Value());
    pending.Value()->answer = Move(answer);
    pending_ = Move(pending.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
