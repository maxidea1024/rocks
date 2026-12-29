#include "DefaultValueEditors.h"
#include "SuggestedValueButton.h"
#include "ValueEditorSupport.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::editor {

namespace {

// 글자 상자 행의 상태다(콜백이 함께 쥔다). shown은 상자에 마지막으로 보인 값 글자다 — 그대로 초점을
// 잃으면 쓰지 않는다(다른 대상 값을 빈 글자로 덮지 않는다).
struct TextBoxEdit {
    explicit TextBoxEdit(Allocator& allocator) noexcept : shown(allocator) {
    }

    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    String shown;
    Allocator* allocator = nullptr;
    // 묶였으면 이 검사를 지난 글만 쓴다(MakeCheckedTextCell).
    InspectorTextCheck check{};
    WeakPtr<ui::EditableTextBox> box{};

    // 지금 값을 shown에 읽는다(다르거나 읽지 못하면 빈 글자).
    Result<void> ReadShown() noexcept {
        shown.Clear();
        FieldValue value(*allocator);
        const auto read = handle.Read(value);
        if (!read || read.Value() != InspectorValueState::Single) {
            return Result<void>::Success();
        }

        return kind == ValueKind::Name ? handle.NameText(value.name, shown)
                                       : shown.TryAssign(value.string.View());
    }

    // 다르면 빈 글자 + 힌트 "Multiple Values"다(UE SPropertyEditorText). SetText는 변경 사건을
    // 내지 않는다.
    Result<void> Show(ui::EditableTextBox& box, bool undetermined) noexcept {
        auto shownText = box.Editor().SetText(shown.View());
        if (!shownText) {
            return shownText;
        }

        return box.Editor().SetHintText(undetermined ? Text(InspectorMultipleValuesText) : Text{});
    }

    // 까닭을 칸 아래에 보이거나 지운다. 보이지 못해도 확정이 막는다.
    void ShowProblem(const Text& problem) noexcept {
        const SharedPtr<ui::EditableTextBox> target = box.Lock();
        if (!target || (problem.IsEmpty() && !target->HasError())) {
            return;
        }

        if (auto shownProblem = target->SetError(problem); !shownProblem) {
            Log::Warning(LogInspector, "The problem of the typed text could not be shown ({Error})",
                         ErrorCodeName(shownProblem.Error()));
        }
    }

    // 검사에 걸린 글의 확정이다. 초점을 잃었으면 앞 값으로 돌린다.
    void Refuse(ui::TextCommitReason reason) noexcept {
        if (reason != ui::TextCommitReason::FocusLost) {
            return;
        }

        ShowProblem({});
        if (const SharedPtr<ui::EditableTextBox> target = box.Lock()) {
            if (auto restored = target->Editor().SetText(shown.View()); !restored) {
                Log::Warning(LogInspector, "The Inspector could not restore the text ({Error})",
                             ErrorCodeName(restored.Error()));
            }
        }
    }

    void Committed(StringView text, ui::TextCommitReason reason) noexcept {
        // Esc(되돌림)는 쓰지 않는다. 처음 글자 그대로 초점을 잃은 것도 쓰지 않는다.
        if (reason == ui::TextCommitReason::Cleared ||
            (reason == ui::TextCommitReason::FocusLost && text == shown.View())) {
            ShowProblem({});
            return;
        }

        if (check.IsBound()) {
            const Text problem = check.Execute(text);
            ShowProblem(problem);
            if (!problem.IsEmpty()) {
                Refuse(reason);
                return;
            }
        }

        FieldValue value(*allocator);
        if (auto made = TextToField(handle, text, value); !made) {
            Log::Warning(LogInspector, "The Inspector could not use the text \"{Text}\" ({Error})",
                         text, ErrorCodeName(made.Error()));
            return;
        }

        SubmitValue(handle, value);
        // Enter는 초점을 놓지 않아 다시 보이기(sync)가 이 칸을 건너뛴다. 이어 친 글을 견주고 되돌릴
        // 기준은 지금 값이다.
        if (auto read = ReadShown(); !read) {
            Log::Warning(LogInspector, "The Inspector could not read the text back ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }
};

Result<InspectorValueCell> MakeTextCell(const InspectorValueArgs& args,
                                        InspectorTextCheck&& check) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<InspectorValueCell>::Failure(ErrorCode::NotFound);
    }

    const ValueKind kind = args.handle.Type().kind;
    if (kind != ValueKind::Utf8String && kind != ValueKind::Name) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto edit = SharedPtr<TextBoxEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->kind = kind;
    edit.Value()->allocator = &args.allocator;
    if (auto read = edit.Value()->ReadShown(); !read) {
        return Result<InspectorValueCell>::Failure(read.Error());
    }

    auto box = SharedPtr<ui::EditableTextBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform, false);
    if (!box) {
        return Result<InspectorValueCell>::Failure(box.Error());
    }

    auto made = box.Value()->Initialize(edit.Value()->shown.View(), args.ui.fontSize);
    if (made && args.item.undetermined) {
        made = box.Value()->Editor().SetHintText(Text(InspectorMultipleValuesText));
    }

    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    const SharedPtr<TextBoxEdit> state = edit.Value();
    if (check.IsBound()) {
        state->check = Move(check);
        state->box = box.Value();
        box.Value()->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
            [state](StringView text) noexcept { state->ShowProblem(state->check.Execute(text)); }));
    }

    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [state](StringView text, ui::TextCommitReason reason) noexcept {
                // 값을 쓰는 사이에 칸이 다시 지어져 이 람다가 사라질 수 있다.
                const SharedPtr<TextBoxEdit> kept = state;
                kept->Committed(text, reason);
            }));
    // 다시 보이기는 같은 상태를 쓴다(shown이 새 값 글자가 된다 — 초점을 잃을 때 비교 기준).
    const auto sync = [state](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shownBox = ui::ElementCast<ui::EditableTextBox>(&element);
        if (shownBox == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        state->handle = next.handle;
        if (auto read = state->ReadShown(); !read) {
            return read;
        }

        // 치던 글이 값의 글로 바뀌므로 그 글의 까닭도 지운다.
        state->ShowProblem({});
        return state->Show(*shownBox, next.item.undetermined);
    };
    InspectorValueCell cell{.element = box.Value(), .sync = InspectorValueSync::CreateLambda(sync)};
    return args.handle.OffersSuggestions() ? MakeSuggestedValue(args, Move(cell))
                                           : Result<InspectorValueCell>::Success(Move(cell));
}

} // namespace

Result<InspectorValueCell> MakeTextBoxValue(const InspectorValueArgs& args) noexcept {
    return MakeTextCell(args, {});
}

Result<InspectorValueCell> MakeCheckedTextCell(const InspectorValueArgs& args,
                                               InspectorTextCheck&& check) noexcept {
    return check.IsBound() ? MakeTextCell(args, Move(check))
                           : Result<InspectorValueCell>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor
