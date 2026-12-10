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

// 글자 상자 행의 상태다(콜백이 함께 쥔다). shown은 상자에 처음 보인 글자다 — 그대로 초점을 잃으면
// 쓰지 않는다(다른 대상 값을 빈 글자로 덮지 않는다).
struct TextBoxEdit {
    explicit TextBoxEdit(Allocator& allocator) noexcept : shown(allocator) {
    }

    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    String shown;
    Allocator* allocator = nullptr;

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

Result<SharedPtr<ui::Element>> MakeTextBoxValue(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    const ValueKind kind = field->value.kind;
    if (kind != ValueKind::Utf8String && kind != ValueKind::Name) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::TypeMismatch);
    }

    auto edit = SharedPtr<TextBoxEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<SharedPtr<ui::Element>>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->kind = kind;
    edit.Value()->allocator = &args.allocator;
    // 다르면 빈 글자 + 힌트 "Multiple Values"다(UE SPropertyEditorText).
    if (!args.item.undetermined) {
        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); read) {
            auto shown = kind == ValueKind::Name
                             ? args.handle.NameText(value.name, edit.Value()->shown)
                             : edit.Value()->shown.TryAssign(value.string.View());
            if (!shown) {
                return Result<SharedPtr<ui::Element>>::Failure(shown.Error());
            }
        }
    }

    auto box = SharedPtr<ui::EditableTextBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform, false);
    if (!box) {
        return Result<SharedPtr<ui::Element>>::Failure(box.Error());
    }

    auto made = box.Value()->Initialize(edit.Value()->shown.View(), args.ui.fontSize);
    if (made && args.item.undetermined) {
        made = box.Value()->Editor().SetHintText(Text(InspectorMultipleValuesText));
    }

    if (!made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    const SharedPtr<TextBoxEdit> state = edit.Value();
    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [state](StringView text, ui::TextCommitReason reason) noexcept {
                state->Committed(text, reason);
            }));
    return Result<SharedPtr<ui::Element>>::Success(box.Value());
}

} // namespace rocks::editor
