#include "ClothFieldRow.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 이름 칸과 값 칸의 비율과 여백이다(UE SSplitter 0.3·0.7, 왼쪽 여백 16·12).
constexpr float ClothFieldNameShare = 0.3f;
// 메뉴 안 설정 판의 이름 칸 몫이다. 최소 폭 300에서 "Remove from Mesh"가 들어간다.
constexpr float ClothPanelNameShare = 0.45f;
constexpr float ClothFieldNameInset = 16.0f;
constexpr float ClothFieldValueInset = 12.0f;
constexpr float ClothFieldRowGap = 2.0f;
// 설정 판의 줄 여백이다(UE Padding 2).
constexpr float ClothPanelPadding = 2.0f;
constexpr float ClothPanelHeadingGap = 4.0f;

Result<void> AddRow(ui::StackPanel& rows, Allocator& allocator,
                    const SharedPtr<ui::TextShaper>& shaper, const Text& name, const Text& toolTip,
                    const SharedPtr<ui::Element>& value, bool fill, float nameShare) noexcept {
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, shaper, name, ui::NormalFontSize);
    if (!line || !label) {
        return Result<void>::Failure(!line ? line.Error() : label.Error());
    }

    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    Result<void> made = Result<void>::Success();
    if (!toolTip.IsEmpty()) {
        made = ui::SetTextToolTip(*label.Value(), allocator, shaper, toolTip);
        if (made) {
            made = ui::SetTextToolTip(*value, allocator, shaper, toolTip);
        }
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .weight = nameShare,
                                                        .before = ClothFieldNameInset,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(
            value, {.rule = ui::StackSizeRule::Fill,
                    .weight = 1.0f - nameShare,
                    .before = ClothFieldValueInset,
                    .after = ClothFieldNameInset,
                    .alignment = ui::StackAlignment::Center,
                    .mainAlignment = fill ? ui::StackAlignment::Fill : ui::StackAlignment::Start});
    }

    if (!made) {
        return made;
    }

    return rows.TryAddSlot(line.Value(), {.before = ClothFieldRowGap, .after = ClothFieldRowGap});
}

} // namespace

Result<void> AddClothFieldRow(ui::StackPanel& rows, Allocator& allocator,
                              const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                              const Text& toolTip, const SharedPtr<ui::Element>& value,
                              bool fill) noexcept {
    return AddRow(rows, allocator, shaper, name, toolTip, value, fill, ClothFieldNameShare);
}

Result<void> AddClothPanelRow(ui::StackPanel& rows, Allocator& allocator,
                              const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                              const Text& toolTip, const SharedPtr<ui::Element>& value,
                              bool fill) noexcept {
    return AddRow(rows, allocator, shaper, name, toolTip, value, fill, ClothPanelNameShare);
}

Result<void> AddClothHeading(ui::StackPanel& rows, Allocator& allocator,
                             const SharedPtr<ui::TextShaper>& shaper, const Text& text) noexcept {
    auto label = ui::MakeStyledLabel(allocator, shaper, text,
                                     {.typeface = ui::Typeface::Bold, .size = ui::SmallFontSize});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    return rows.TryAddSlot(label.Value(), {.before = ClothPanelHeadingGap,
                                           .after = ClothPanelPadding,
                                           .crossBefore = ClothPanelHeadingGap});
}

Result<SharedPtr<ui::Button>> AddClothButton(ui::StackPanel& rows, Allocator& allocator,
                                             const SharedPtr<ui::TextShaper>& shaper,
                                             const Text& text,
                                             Delegate<void()>&& onClicked) noexcept {
    using ButtonResult = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, shaper, text, ui::NormalFontSize);
    if (!button || !label) {
        return ButtonResult::Failure(!button ? button.Error() : label.Error());
    }

    auto made = button.Value()->Construct({.content = label.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    if (made) {
        made = rows.TryAddSlot(button.Value(), {.before = ClothPanelHeadingGap,
                                                .after = ClothPanelPadding,
                                                .crossAfter = ClothPanelPadding,
                                                .alignment = ui::StackAlignment::End});
    }

    return made ? ButtonResult::Success(button.Value()) : ButtonResult::Failure(made.Error());
}

} // namespace rocks::editor
