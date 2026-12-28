#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphQuestion.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace animation_graph_question {

constexpr TextLiteral TitleText =
    Loc("AnimationGraphEditor.Question.Title", "Animation Graph Editor");

ui::AppMessageType TypeOf(AnimationGraphQuestionKind kind) noexcept {
    switch (kind) {
    case AnimationGraphQuestionKind::ApplyBeforeClose:
        return ui::AppMessageType::YesNoCancel;
    case AnimationGraphQuestionKind::DiscardErrors:
    case AnimationGraphQuestionKind::Confirm:
        return ui::AppMessageType::YesNo;
    case AnimationGraphQuestionKind::Failed:
        break;
    }

    return ui::AppMessageType::Ok;
}

} // namespace animation_graph_question

struct AnimationGraphQuestion::Pending {
    SharedPtr<ui::MessageDialog> dialog;
    Answer answer;
};

AnimationGraphQuestion::AnimationGraphQuestion(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationGraphQuestion::~AnimationGraphQuestion() noexcept {
    Cancel();
}

bool AnimationGraphQuestion::IsOpen() const noexcept {
    return pending_ && pending_->dialog && pending_->dialog->IsOpen();
}

void AnimationGraphQuestion::Cancel() noexcept {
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

Result<void> AnimationGraphQuestion::Open(const ui::Element& from,
                                          const SharedPtr<ui::TextShaper>& shaper,
                                          AnimationGraphQuestionKind kind, Text&& message,
                                          Answer&& answer) noexcept {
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

    const bool isFailure = kind == AnimationGraphQuestionKind::Failed;
    if (auto ready =
            dialog.Value()->Initialize({.category = isFailure ? ui::AppMessageCategory::Error
                                                              : ui::AppMessageCategory::Warning,
                                        .type = animation_graph_question::TypeOf(kind),
                                        .message = Move(message),
                                        .title = Text(animation_graph_question::TitleText)});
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
