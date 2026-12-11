#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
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

    // 행 값을 shown에 읽는다(다르거나 읽지 못하면 빈 글자).
    Result<void> ReadShown(const InspectorValueArgs& args) noexcept {
        shown.Clear();
        if (args.item.undetermined) {
            return Result<void>::Success();
        }

        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); !read) {
            return Result<void>::Success();
        }

        return kind == ValueKind::Name ? args.handle.NameText(value.name, shown)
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

    void Committed(StringView text, ui::TextCommitReason reason) noexcept {
        // Esc(되돌림)는 쓰지 않는다. 처음 글자 그대로 초점을 잃은 것도 쓰지 않는다.
        if (reason == ui::TextCommitReason::Cleared ||
            (reason == ui::TextCommitReason::FocusLost && text == shown.View())) {
            return;
        }

        FieldValue value(*allocator);
        value.kind = kind;
        if (kind == ValueKind::Name) {
            auto name = handle.MakeName(text);
            if (!name) {
                Log::Warning(LogInspector,
                             "The Inspector could not make the name \"{Text}\" ({Error})", text,
                             ErrorCodeName(name.Error()));
                return;
            }

            value.name = name.Value();
        } else if (auto assigned = value.string.TryAssign(text); !assigned) {
            Log::Warning(LogInspector, "The Inspector could not keep the text ({Error})",
                         ErrorCodeName(assigned.Error()));
            return;
        }

        SubmitValue(handle, value);
    }
};

} // namespace

Result<InspectorValueCell> MakeTextBoxValue(const InspectorValueArgs& args) noexcept {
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
    if (auto read = edit.Value()->ReadShown(args); !read) {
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
    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [state](StringView text, ui::TextCommitReason reason) noexcept {
                state->Committed(text, reason);
            }));
    // 다시 보이기는 같은 상태를 쓴다(shown이 새 값 글자가 된다 — 초점을 잃을 때 비교 기준).
    const auto sync = [state](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shownBox = ui::ElementCast<ui::EditableTextBox>(&element);
        if (shownBox == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto read = state->ReadShown(next); !read) {
            return read;
        }

        return state->Show(*shownBox, next.item.undetermined);
    };
    return Result<InspectorValueCell>::Success(
        InspectorValueCell{.element = box.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor
