#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Meta/EditorMetadata.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>

namespace rocks::editor {

namespace {

// 행 값의 숫자다(다르면 값 없음 — 미정 글자, 읽지 못하면 값 없음 — 행은 읽기 전용).
Optional<double> ReadNumber(const InspectorValueArgs& args) noexcept {
    if (args.item.undetermined) {
        return {};
    }

    FieldValue value(args.allocator);
    if (auto read = args.handle.Read(value); !read) {
        return {};
    }

    return FieldNumber(value);
}

// 편집 메타 수(EditorMetadata 2.3절)의 값이다(없으면 빈 값).
Optional<double> EditNumberValue(const EditNumber& number) noexcept {
    switch (number.kind) {
    case EditNumber::Kind::Int:
        return static_cast<double>(number.integer);
    case EditNumber::Kind::UInt:
        return static_cast<double>(number.unsignedValue);
    case EditNumber::Kind::Float:
        return number.real;
    case EditNumber::Kind::None:
        break;
    }

    return {};
}

// 필드 메타의 범위·끌기 범위·Step·지수·단위를 칸에 건다(29장 ST6c1 세부 6 — 원소 행은 컨테이너
// 필드 메타). Exclusive 끝은 칸에서 닫힌 범위로 보이고 거부는 명령이 한다(18.6절 7단계).
Result<void> ApplyNumericMeta(ui::NumericEntryBox& entry, const FieldSchema& field) noexcept {
    if (field.editor == nullptr) {
        return Result<void>::Success();
    }

    const FieldEditorMeta& meta = *field.editor;
    if (auto ranged = entry.SetValueRange(EditNumberValue(meta.min), EditNumberValue(meta.max));
        !ranged) {
        return ranged;
    }

    const EditSliderRange slider = EffectiveSliderRange(meta);
    if (slider.ranged) {
        if (auto ranged =
                entry.SetSliderRange(EditNumberValue(slider.low), EditNumberValue(slider.high));
            !ranged) {
            return ranged;
        }
    }

    if (const Optional<double> step = EditNumberValue(meta.step); step) {
        if (auto stepped = entry.SetDelta(step.Value()); !stepped) {
            return stepped;
        }
    }

    if (meta.sliderExponent != 0.0 && entry.Spin() != nullptr) {
        if (auto curved = entry.Spin()->SetSliderExponent(static_cast<float>(meta.sliderExponent));
            !curved) {
            return curved;
        }
    }

    return entry.SetUnits(FieldUnitOptions(&field));
}

// SetValue는 값 사건을 내지 않는다. 끌기 중인 칸은 원본이 부르지 않는다(STD113).
Result<void> SyncNumeric(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* entry = ui::ElementCast<ui::NumericEntryBox>(&element);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return entry->SetValue(ReadNumber(args));
}

} // namespace

Result<InspectorValueCell> MakeNumericValue(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<InspectorValueCell>::Failure(ErrorCode::NotFound);
    }

    if (!IsNumericValueKind(args.handle.Type().kind)) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform);
    if (!box) {
        return Result<InspectorValueCell>::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(args.ui.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(NumericKindOf(args.handle.Type().kind));
    }

    if (made) {
        made = ApplyNumericMeta(entry, *field);
    }

    if (made) {
        made = entry.SetUndeterminedText(Text(InspectorMultipleValuesText));
    }

    if (made) {
        made = entry.SetValue(ReadNumber(args));
    }

    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    auto edit = SharedPtr<InspectorNumericEdit>::TryMake(args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->kind = args.handle.Type().kind;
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
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = box.Value(), .sync = InspectorValueSync::CreateStatic(&SyncNumeric)});
}

} // namespace rocks::editor
