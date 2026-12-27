#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditRanges.h>
#include <Object/EditorDisplayText.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

StringView EditorTextView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

StringView FieldNameOf(const FieldHandle& handle) noexcept {
    const FieldSchema* field = handle.Field();
    return field != nullptr ? EditorTextView(field->name) : StringView("(gone)");
}

// Core DisplayUnit은 맨 앞 None을 뺀 나머지가 UiFramework NumericUnit과 같은 순서다(둘 다 UE EUnit
// 순서). 처음·가운데·끝 열거자로 순서가 어긋나지 않았는지 컴파일 때 본다.
constexpr bool SameUnitOrder(DisplayUnit display, ui::NumericUnit numeric) noexcept {
    return static_cast<uint32>(display) == static_cast<uint32>(numeric) + 1;
}

static_assert(SameUnitOrder(DisplayUnit::Micrometers, ui::NumericUnit::Micrometers));
static_assert(SameUnitOrder(DisplayUnit::Fahrenheit, ui::NumericUnit::Farenheit));
static_assert(SameUnitOrder(DisplayUnit::Seconds, ui::NumericUnit::Seconds));
static_assert(SameUnitOrder(DisplayUnit::PixelsPerInch, ui::NumericUnit::PixelsPerInch));
static_assert(SameUnitOrder(DisplayUnit::GigaPascals, ui::NumericUnit::GigaPascals));
static_assert(static_cast<uint32>(ui::NumericUnit::GigaPascals) + 1 ==
              static_cast<uint32>(ui::NumericUnit::Unspecified));

// 단추 줄의 다시 보이기 상태다(칸 위임이 함께 쥔다).
struct ButtonRowSync {
    InspectorValueSync inner;
    InspectorButtonEnabled enabled = nullptr;
};

// 줄의 첫 자식이 안쪽 칸, 마지막 자식이 단추다(지어진 뒤 바뀌지 않는다).
Result<void> SyncButtonRow(const ButtonRowSync& state, ui::Element& element,
                           const InspectorValueArgs& next) noexcept {
    auto* row = ui::ElementCast<ui::HorizontalStack>(&element);
    if (row == nullptr || row->ChildCount() == 0) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (state.enabled != nullptr) {
        row->ChildAt(row->ChildCount() - 1)->SetEnabled(state.enabled(next.handle));
    }

    return state.inner.IsBound() ? state.inner.Execute(*row->ChildAt(0), next)
                                 : Result<void>::Success();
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

// 강제 범위의 끝 number를 명령과 같은 함수로 자른 값이다(끝을 뺀 범위면 안쪽 첫 값).
Optional<double> ClosedLimit(const FieldEditorMeta& meta, const EditNumber& number, ValueKind kind,
                             Allocator& allocator) noexcept {
    const Optional<double> limit = EditNumberValue(number);
    if (!limit) {
        return {};
    }

    FieldValue value(allocator);
    if (!NumberToField(kind, limit.Value(), value) || !ClampToEditRange(meta, value)) {
        return limit;
    }

    return FieldNumber(value);
}

} // namespace

InspectorNumberLimits NumberLimitsOf(const FieldHandle& handle, ValueKind kind,
                                     Allocator& allocator) noexcept {
    InspectorNumberLimits limits;
    Array<const FieldEditorMeta*> metas(allocator);
    if (!handle.PathMetas(metas)) {
        metas.Clear();
        const FieldSchema* field = handle.Field();
        if (field == nullptr || field->editor == nullptr || !metas.TryPushBack(field->editor)) {
            return limits;
        }
    }

    for (const FieldEditorMeta* meta : metas) {
        if (const auto low = ClosedLimit(*meta, meta->min, kind, allocator);
            low && (!limits.minimum || low.Value() > limits.minimum.Value())) {
            limits.minimum = low;
        }

        if (const auto high = ClosedLimit(*meta, meta->max, kind, allocator);
            high && (!limits.maximum || high.Value() < limits.maximum.Value())) {
            limits.maximum = high;
        }

        if (const EditSliderRange slider = EffectiveSliderRange(*meta); slider.ranged) {
            limits.sliderMinimum = EditNumberValue(slider.low);
            limits.sliderMaximum = EditNumberValue(slider.high);
        }

        if (const Optional<double> step = EditNumberValue(meta->step)) {
            limits.step = step;
        }

        if (meta->sliderExponent != 0.0) {
            limits.sliderExponent = meta->sliderExponent;
        }
    }

    // 배치가 준 범위가 필드의 것보다 앞선다.
    if (const auto slider = handle.RowSliderRange()) {
        limits.sliderMinimum = slider->low;
        limits.sliderMaximum = slider->high;
    }

    // 끌기 범위는 겹친 강제 범위 안이다. 남는 폭이 없으면 범위 없는 끌기다.
    if (limits.sliderMinimum && limits.sliderMaximum) {
        double low = limits.sliderMinimum.Value();
        double high = limits.sliderMaximum.Value();
        low = limits.minimum ? math::Max(low, limits.minimum.Value()) : low;
        high = limits.maximum ? math::Min(high, limits.maximum.Value()) : high;
        limits.sliderMinimum = low < high ? Optional<double>(low) : Optional<double>();
        limits.sliderMaximum = low < high ? Optional<double>(high) : Optional<double>();
    }

    return limits;
}

Result<void> ApplyNumberLimits(ui::NumericEntryBox& entry,
                               const InspectorNumberLimits& limits) noexcept {
    auto applied = entry.SetValueRange(limits.minimum, limits.maximum);
    if (applied && limits.sliderMinimum && limits.sliderMaximum) {
        applied = entry.SetSliderRange(limits.sliderMinimum, limits.sliderMaximum);
    }

    if (applied && limits.step) {
        applied = entry.SetDelta(limits.step.Value());
    }

    if (applied && limits.sliderExponent != 0.0 && entry.Spin() != nullptr) {
        applied = entry.Spin()->SetSliderExponent(static_cast<float>(limits.sliderExponent));
    }

    return applied;
}

Result<void> ApplyNumberLimits(ui::VectorInputBox& box,
                               const InspectorNumberLimits& limits) noexcept {
    for (uint32 component = 0; component < box.ComponentCount(); ++component) {
        ui::NumericEntryBox* entry = box.Entry(component);
        if (entry == nullptr) {
            continue;
        }

        if (auto applied = ApplyNumberLimits(*entry, limits); !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

ui::NumericUnitOptions FieldUnitOptions(const FieldSchema* field) noexcept {
    ui::NumericUnitOptions units;
    if (field == nullptr || field->editor == nullptr || field->editor->units == DisplayUnit::None) {
        return units;
    }

    units.underlying = static_cast<ui::NumericUnit>(static_cast<uint32>(field->editor->units) - 1);
    if (HasFlag(field->editor->flags, FieldEditFlags::FixedUnits)) {
        units.display = units.underlying;
    } else {
        units.bestFit = true;
    }

    return units;
}

Text InspectorEmptyComboText(const InspectorValueArgs& args) noexcept {
    return args.item.undetermined ? Text(InspectorMultipleValuesText) : Text{};
}

Text InspectorTypeComboText(Span<const InspectorTypeChoice> choices, usize index,
                            bool hasNone) noexcept {
    if (hasNone && index == 0) {
        return Text(InspectorComboNoneText);
    }

    const usize choice = hasNone ? index - 1 : index;
    return choice < choices.Size() ? choices[choice].displayName.Clone() : Text{};
}

void WarnHandleError(const FieldHandle& handle, StringView action, ErrorCode error) noexcept {
    Log::Warning(LogInspector, "The Inspector could not {Action} {Field} ({Error})", action,
                 FieldNameOf(handle), ErrorCodeName(error));
}

bool IsNumericValueKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return true;
    default:
        return false;
    }
}

ui::NumericKind NumericKindOf(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Int8:
        return ui::NumericKind::Int8;
    case ValueKind::Int16:
        return ui::NumericKind::Int16;
    case ValueKind::Int32:
        return ui::NumericKind::Int32;
    case ValueKind::Int64:
        return ui::NumericKind::Int64;
    case ValueKind::UInt8:
        return ui::NumericKind::UInt8;
    case ValueKind::UInt16:
        return ui::NumericKind::UInt16;
    case ValueKind::UInt32:
        return ui::NumericKind::UInt32;
    case ValueKind::UInt64:
        return ui::NumericKind::UInt64;
    case ValueKind::Float32:
        return ui::NumericKind::Float;
    default:
        return ui::NumericKind::Double;
    }
}

Optional<double> FieldNumber(const FieldValue& value) noexcept {
    switch (value.kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return static_cast<double>(value.signedInteger);
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        return static_cast<double>(value.unsignedInteger);
    case ValueKind::Float32:
        return static_cast<double>(value.float32);
    case ValueKind::Float64:
        return value.float64;
    default:
        return {};
    }
}

Result<void> NumberToField(ValueKind kind, double number, FieldValue& out) noexcept {
    if (!IsNumericValueKind(kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (!math::IsFinite(number)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double rounded = ui::RoundToNumericKind(number, NumericKindOf(kind));
    out.kind = kind;
    out.present = true;
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        out.signedInteger = static_cast<int64>(rounded);
        break;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        out.unsignedInteger = static_cast<uint64>(rounded);
        break;
    case ValueKind::Float32:
        out.float32 = static_cast<float>(rounded);
        break;
    default:
        out.float64 = rounded;
        break;
    }

    return Result<void>::Success();
}

int32 InspectorEnumOptions::IndexOf(int64 value) const noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == value) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> BuildEnumOptions(const EnumSchema& schema, InspectorEnumOptions& out) noexcept {
    out.views.Clear();
    out.values.Clear();
    out.texts.Clear();
    out.helps.Clear();
    for (usize enumeratorIndex = 0; enumeratorIndex < schema.values.Size(); ++enumeratorIndex) {
        const EnumeratorSchema& enumerator = schema.values[enumeratorIndex];
        if ((enumerator.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0) {
            continue;
        }

        if (auto pushed = out.values.TryPushBack(enumerator.value); !pushed) {
            return pushed;
        }

        auto shown = EnumeratorDisplayName(schema, enumeratorIndex);
        if (!shown) {
            return Result<void>::Failure(shown.Error());
        }

        if (auto pushed = out.texts.TryPushBack(Move(shown.Value())); !pushed) {
            return pushed;
        }

        auto help = EnumeratorHelp(schema, enumeratorIndex);
        if (!help) {
            return Result<void>::Failure(help.Error());
        }

        if (auto pushed = out.helps.TryPushBack(Move(help.Value())); !pushed) {
            return pushed;
        }
    }

    // 원문 view는 Text 배열이 다 찬 뒤에 만든다(SourcePattern은 그 Text를 바꾸기 전까지 유효하다 —
    // 배열이 자라며 옮기기 전에 만들지 않는다).
    for (const Text& text : out.texts) {
        if (auto pushed = out.views.TryPushBack(text.SourcePattern()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<Text> HiddenEnumeratorText(const EnumSchema& schema, int64 value) noexcept {
    for (usize index = 0; index < schema.values.Size(); ++index) {
        const EnumeratorSchema& enumerator = schema.values[index];
        if (enumerator.value == value &&
            (enumerator.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0) {
            return EnumeratorDisplayName(schema, index);
        }
    }

    return Result<Text>::Success(Text{});
}

Optional<double> ReadMemberNumber(const FieldHandle& parent, StringView member,
                                  Allocator& allocator) noexcept {
    const FieldHandle child = parent.Child(member);
    FieldValue value(allocator);
    auto read = child.Read(value);
    if (!read || read.Value() == InspectorValueState::Multiple) {
        return {};
    }

    return FieldNumber(value);
}

Result<void> TextToField(const FieldHandle& handle, StringView text, FieldValue& out) noexcept {
    out.kind = handle.Type().kind;
    if (out.kind == ValueKind::Utf8String) {
        return out.string.TryAssign(text);
    }

    if (out.kind != ValueKind::Name) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto name = handle.MakeName(text);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.name = name.Value();
    return Result<void>::Success();
}

void SubmitValue(const FieldHandle& handle, const FieldValue& value) noexcept {
    if (auto set = handle.Set(value); !set) {
        WarnHandleError(handle, "edit", set.Error());
    }
}

Result<SharedPtr<ui::Button>> MakeValueIconButton(const InspectorValueArgs& args,
                                                  ui::VectorImageKey icon, const Text& toolTip,
                                                  Delegate<void()>&& onClicked) noexcept {
    return MakeValueIconButton(args.allocator, args.ui.shaper, icon, toolTip, Move(onClicked));
}

Result<SharedPtr<ui::Button>> MakeValueIconButton(Allocator& allocator,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  ui::VectorImageKey icon, const Text& toolTip,
                                                  Delegate<void()>&& onClicked) noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return Result<SharedPtr<ui::Button>>::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(InspectorValueIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, InspectorValueIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    if (!built) {
        return Result<SharedPtr<ui::Button>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Button>>::Success(button.Value());
}

Result<InspectorValueCell> MakeButtonRow(const InspectorValueArgs& args,
                                         InspectorValueCell&& inside,
                                         const SharedPtr<ui::Element>& button,
                                         ui::StackAlignment alignment,
                                         InspectorButtonEnabled enabled) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    if (!row) {
        return Result<InspectorValueCell>::Failure(row.Error());
    }

    if (inside.element) {
        if (auto added = row.Value()->TryAddChild(inside.element); !added) {
            return Result<InspectorValueCell>::Failure(added.Error());
        }

        if (auto filled = row.Value()->SetSlotLayout(
                *inside.element, ui::StackSlot{.rule = ui::StackSizeRule::Fill});
            !filled) {
            return Result<InspectorValueCell>::Failure(filled.Error());
        }
    }

    if (auto added = row.Value()->TryAddChild(button); !added) {
        return Result<InspectorValueCell>::Failure(added.Error());
    }

    const ui::StackSlot slot{.before = inside.element ? InspectorValueButtonGap : 0.0f,
                             .alignment = alignment};
    if (auto placed = row.Value()->SetSlotLayout(*button, slot); !placed) {
        return Result<InspectorValueCell>::Failure(placed.Error());
    }

    if (enabled != nullptr) {
        button->SetEnabled(enabled(args.handle));
    }

    if (!inside.sync.IsBound() && enabled == nullptr) {
        return Result<InspectorValueCell>::Success(InspectorValueCell{.element = row.Value()});
    }

    auto state = SharedPtr<ButtonRowSync>::TryMake(
        args.allocator, ButtonRowSync{.inner = Move(inside.sync), .enabled = enabled});
    if (!state) {
        return Result<InspectorValueCell>::Failure(state.Error());
    }

    const SharedPtr<ButtonRowSync> shared = state.Value();
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = row.Value(),
        .sync = InspectorValueSync::CreateLambda(
            [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
                return SyncButtonRow(*shared, element, next);
            })});
}

void InspectorNumericEdit::BeginDrag() noexcept {
    FieldValue current(*allocator);
    if (auto read = handle.Read(current); read) {
        const Optional<double> number = FieldNumber(current);
        start = number ? *number : 0;
    }

    if (auto begun = handle.BeginDrag(); !begun) {
        WarnHandleError(handle, "start dragging", begun.Error());
    }
}

void InspectorNumericEdit::Changed(double number) noexcept {
    if (!handle.IsDragging()) {
        return;
    }

    FieldValue value(*allocator);
    if (auto converted = NumberToField(kind, number, value); !converted) {
        WarnHandleError(handle, "drag", converted.Error());
        return;
    }

    if (auto updated = handle.UpdateDrag(value); !updated) {
        WarnHandleError(handle, "drag", updated.Error());
    }
}

void InspectorNumericEdit::Committed(double number) noexcept {
    FieldValue value(*allocator);
    if (auto converted = NumberToField(kind, number, value); !converted) {
        WarnHandleError(handle, "edit", converted.Error());
        if (handle.IsDragging()) {
            (void)handle.CancelDrag();
        }

        return;
    }

    if (!handle.IsDragging()) {
        SubmitValue(handle, value);
        return;
    }

    // 시작 값으로 끝난 끌기(Esc 취소·제자리 놓기)는 기록 없이 취소한다.
    const Optional<double> finished = FieldNumber(value);
    const bool unchanged = finished && *finished == start;
    auto ended = unchanged ? handle.CancelDrag() : handle.CommitDrag(value);
    if (!ended) {
        WarnHandleError(handle, "finish dragging", ended.Error());
    }
}

} // namespace rocks::editor
