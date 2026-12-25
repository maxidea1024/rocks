#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshSettingNumbers.h"

#include <Core/Text/String.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Numeric/NumericFormat.h>

namespace rocks::editor {

Optional<double> FieldLimit(const EditNumber& number) noexcept {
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

double ClampToField(const FieldSchema* field, double value, double scale) noexcept {
    if (field == nullptr || field->editor == nullptr) {
        return value;
    }

    if (const Optional<double> low = FieldLimit(field->editor->min);
        low && value < low.Value() * scale) {
        value = low.Value() * scale;
    }

    if (const Optional<double> high = FieldLimit(field->editor->max);
        high && value > high.Value() * scale) {
        value = high.Value() * scale;
    }

    return value;
}

bool ShowsSameNumber(double left, double right, ui::NumericKind kind,
                     Allocator& allocator) noexcept {
    if (left == right) {
        return true;
    }

    String leftText(allocator);
    String rightText(allocator);
    return ui::FormatNumber(left, {.kind = kind}, leftText).IsOk() &&
           ui::FormatNumber(right, {.kind = kind}, rightText).IsOk() &&
           leftText.View() == rightText.View();
}

Result<void> ShowNumber(ui::NumericEntryBox& box, ui::NumericKind kind, double shown, double value,
                        Allocator& allocator) noexcept {
    if (auto set = box.SetValue(value); !set) {
        return set;
    }

    ui::EditableText* editor = nullptr;
    if (const ui::SpinBox* spin = box.Spin()) {
        editor = spin->IsEditing() ? spin->Editor() : nullptr;
    } else if (ui::EditableTextBox* text = box.TextBox()) {
        editor = text->Editor().IsFocused() ? &text->Editor() : nullptr;
    }

    if (editor == nullptr || shown == value) {
        return Result<void>::Success();
    }

    String before(allocator);
    String after(allocator);
    if (auto made = ui::FormatNumber(shown, {.kind = kind}, before); !made) {
        return made;
    }

    if (auto made = ui::FormatNumber(value, {.kind = kind}, after); !made) {
        return made;
    }

    if (editor->GetText() != before.View()) {
        return Result<void>::Success();
    }

    if (auto set = editor->SetText(after.View()); !set) {
        return set;
    }

    // 스핀 칸은 Esc에 초점을 받을 때의 글로 돌아간다. 그 글도 새 값으로 바꾼다(껐다 켜면 지금 글을
    // 기억한다) — 옛 값이 되살아나지 않게 한다. 다른 칸은 Esc 되돌리기가 없다.
    if (box.Spin() != nullptr) {
        editor->SetRevertTextOnEscape(false);
        editor->SetRevertTextOnEscape(true);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
