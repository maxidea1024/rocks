#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"

#include <EditorBackend/Documents/EditDocument.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Element.h>

// 창을 닫기 전에 적용하지 않은 LOD 설정을 묻는다(Docs/Design/MeshEditor 9.7절 — UE
// FStaticMeshEditor::OnRequestClose). 언제 묻고 답에 따라 무엇을 닫는지는 셸이 정한다(RocksStrata
// 33.15절).
namespace rocks::editor {

namespace {

// UE FStaticMeshEditor::OnRequestClose의 글이다(StaticMeshEditor.cpp 2731행).
constexpr TextLiteral ApplyBeforeCloseText =
    Loc("MeshEditor.Details.ApplyBeforeClose",
        "Would you like to apply level of detail changes to {Name}?\n\n(No will lose all "
        "changes!)");

} // namespace

bool MeshDetailsLayout::HasUnapplied() const noexcept {
    return CanEdit() && IsApplyNeeded();
}

Result<void> MeshDetailsLayout::AskBeforeClose(const ui::Element& from,
                                               CloseReply&& reply) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (closeReply_.IsBound() || (dialog_ && dialog_->IsOpen())) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!HasUnapplied()) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    // 이름은 물을 때 읽는다(창을 연 뒤 이름을 바꿨을 수 있다).
    String name(allocator_);
    if (auto named = AssetNameOf(mesh_, name); !named) {
        return named;
    }

    Text message = Text::Format(ApplyBeforeCloseText, {{"Name", Text::FromValue(name.View())}});
    auto answered =
        CloseAnswer::CreateLambda([weak = WeakFromThis()](ui::AppReturnType answer) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerClose(answer);
            }
        });
    if (closeHook_.IsBound()) {
        closeReply_ = Move(reply);
        closeHook_.Execute(message, Move(answered));
        return Result<void>::Success();
    }

    if (!rowUi_.shaper) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, rowUi_.shaper,
                                                        rowUi_.platform);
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

    closeReply_ = Move(reply);
    dialog_ = dialog.Value();
    return Result<void>::Success();
}

void MeshDetailsLayout::AnswerClose(ui::AppReturnType answer) noexcept {
    // Release가 물음을 닫았으면 답할 곳이 없다.
    if (!started_ || !closeReply_.IsBound()) {
        return;
    }

    dialog_.Reset();
    // 적용이 실패하면 닫지 않는다(까닭은 ApplyChanges가 로그로 남긴다). 버리기는 창이 닫힐 때
    // Release가 한다: 끝내기는 뒤의 저장 물음에서 취소될 수 있다.
    const bool close =
        answer == ui::AppReturnType::No || (answer == ui::AppReturnType::Yes && ApplyChanges());
    // 답을 받은 셸이 다시 물을 수 있으므로 비운 뒤 부른다.
    CloseReply reply = Move(closeReply_);
    closeReply_ = {};
    reply.Execute(close);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
