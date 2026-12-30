#include "AnimationNamePickerRows.h"

#include "AnimationNamePicker.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_name_picker_rows {

constexpr Vec4 RowPadding{8.0f, 0.0f, 4.0f, 0.0f};

constexpr TextLiteral CreateText =
    Loc("AnimationNames.Picker.Create", "Create ''{Name}''",
        {.note = "Row of a name list. It makes a new name from the typed text."});

} // namespace animation_name_picker_rows

uint32 AnimationNamePickerRows::RootCount() const noexcept {
    return static_cast<uint32>(picker_.RowCount());
}

uint64 AnimationNamePickerRows::RootKey(uint32 index) const noexcept {
    return KeyOf(index);
}

Result<SharedPtr<ui::Element>> AnimationNamePickerRows::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
    if (!row || !label) {
        return Made::Failure(!row ? row.Error() : label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    // 바탕은 목록이 칠한다.
    auto ready = row.Value()->SetStyleBrush(ui::StyleBrush::None());
    ready = ready ? row.Value()->SetPadding(animation_name_picker_rows::RowPadding) : Move(ready);
    ready = ready ? row.Value()->TryAddChild(label.Value()) : Move(ready);
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    row.Value()->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<void> AnimationNamePickerRows::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = RowOf(item.key);
    if (index >= picker_.RowCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Text name = Text::FromValue(picker_.NameAt(index));
    const Text shown = picker_.IsCreateRow(index)
                           ? animation_name_picker_rows::CreateText.Format({{"Name", name}})
                           : name.Clone();
    auto bound = ui::BindPlainLabel(ui::StaticElementCast<ui::TextLabel>(*row.ChildAt(0)),
                                    picker_.Shaper(), shown, ui::NormalFontSize);
    return bound ? ui::SetTextToolTip(row, allocator_, picker_.Shaper(), shown) : Move(bound);
}

} // namespace rocks::editor
