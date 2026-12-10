#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/NumericEntryBox.h>

namespace rocks::editor {

Result<SharedPtr<ui::Element>> MakeNumericValue(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    if (!IsNumericValueKind(field->value.kind)) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::TypeMismatch);
    }

    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform);
    if (!box) {
        return Result<SharedPtr<ui::Element>>::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(args.ui.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(NumericKindOf(field->value.kind));
    }

    if (made) {
        made = entry.SetUndeterminedText(Text(InspectorMultipleValuesText));
    }

    // 다르면 값 없음(미정 글자), 읽지 못하면 값 없음이다(행은 읽기 전용).
    Optional<double> shown{};
    if (!args.item.undetermined) {
        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); read) {
            shown = FieldNumber(value);
        }
    }

    if (made) {
        made = entry.SetValue(shown);
    }

    if (!made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    auto edit = SharedPtr<InspectorNumericEdit>::TryMake(args.allocator);
    if (!edit) {
        return Result<SharedPtr<ui::Element>>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->kind = field->value.kind;
    edit.Value()->allocator = &args.allocator;
    const SharedPtr<InspectorNumericEdit> state = edit.Value();
    // 끌기: 시작 → 값마다 갱신 → 놓기(확정 사건 — 시작 값이면 취소). 끌기 밖 확정(Enter·초점
    // 잃음·화살표)은 Set 하나다(29.4절 4).
    entry.SetOnDragBegin(
        Delegate<void()>::CreateLambda([state]() noexcept { state->BeginDrag(); }));
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [state](double number) noexcept { state->Changed(number); }));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [state](double number, ui::SpinCommitReason) noexcept { state->Committed(number); }));
    entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda([state](double number) noexcept {
        // 확정 사건이 끌기를 끝내지 못했으면(확정 없는 끝) 여기서 끝낸다.
        if (state->handle.IsDragging()) {
            state->Committed(number);
        }
    }));
    return Result<SharedPtr<ui::Element>>::Success(box.Value());
}

} // namespace rocks::editor
