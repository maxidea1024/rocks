#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkinWeightControls.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

Result<SharedPtr<ui::SegmentedControl>>
MakeSkinWeightBar(Allocator& allocator, const InspectorRowUi& rowUi,
                  Span<const SkinWeightChoice> choices, TextLiteral toolTip, uint64 value,
                  Delegate<void(uint64)>&& onChosen) noexcept {
    using Made = Result<SharedPtr<ui::SegmentedControl>>;
    constexpr usize MaxChoices = 4;
    if (choices.Size() > MaxChoices) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto bar = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi.shaper);
    if (!bar) {
        return Made::Failure(bar.Error());
    }

    ui::SegmentOption options[MaxChoices];
    for (usize index = 0; index < choices.Size(); ++index) {
        options[index].value = choices[index].value;
        options[index].text = Text(choices[index].text);
        options[index].toolTip = Text(toolTip);
    }

    const uint64 initial[] = {value};
    auto ready =
        bar.Value()->Initialize({.options = Span<const ui::SegmentOption>(options, choices.Size()),
                                 .initial = initial,
                                 .fontSize = rowUi.fontSize});
    bar.Value()->SetOnValueChanged(Move(onChosen));
    return ready ? Move(bar) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::Button>> MakeSkinWeightButton(Allocator& allocator,
                                                   const InspectorRowUi& rowUi, TextLiteral label,
                                                   TextLiteral toolTip,
                                                   Delegate<void()>&& onClicked) noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto text = ui::MakePlainLabel(allocator, rowUi.shaper, Text(label), rowUi.fontSize);
    if (!button || !text) {
        return Made::Failure(!button ? button.Error() : text.Error());
    }

    auto ready = button.Value()->Construct({.content = text.Value(),
                                            .horizontalAlignment = ui::StackAlignment::Center,
                                            .verticalAlignment = ui::StackAlignment::Center,
                                            .onClicked = Move(onClicked)});
    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator, rowUi.shaper, Text(toolTip));
    }

    return ready ? Move(button) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::SpinBox>> MakeSkinWeightNumber(Allocator& allocator,
                                                    const InspectorRowUi& rowUi,
                                                    const SkinWeightRange& range, double value,
                                                    const Text& toolTip) noexcept {
    using Made = Result<SharedPtr<ui::SpinBox>>;
    auto spin = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, rowUi.shaper, rowUi.platform);
    if (!spin) {
        return Made::Failure(spin.Error());
    }

    ui::SpinBox& box = *spin.Value();
    auto ready = box.Initialize(rowUi.fontSize);
    if (ready) {
        ready =
            box.SetNumericKind(range.isInteger ? ui::NumericKind::Int32 : ui::NumericKind::Float);
    }

    if (ready) {
        ready = box.SetValueRange(range.minimum, range.maximum);
    }

    if (ready) {
        ready = box.SetValue(value);
    }

    if (ready && !toolTip.IsEmpty()) {
        ready = ui::SetTextToolTip(box, allocator, rowUi.shaper, toolTip);
    }

    return ready ? Move(spin) : Made::Failure(ready.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
