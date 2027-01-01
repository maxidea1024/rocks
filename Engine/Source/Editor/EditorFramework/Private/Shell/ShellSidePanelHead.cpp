#include "ShellSidePanelHead.h"

#include <Core/Move.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float HeadHeight = 26.0f;
constexpr float IconSize = 16.0f;
constexpr Vec4 RowPadding{6, 0, 6, 0};
// 이름이 양 끝의 그림과 단추를 덮지 않게 비우는 폭이다. 가운데에 오도록 양쪽이 같다.
constexpr Vec4 NamePadding{58, 0, 58, 0};

} // namespace

Result<SharedPtr<ui::Element>>
MakeShellSidePanelHead(Allocator& allocator, ui::VectorImageKey icon,
                       const SharedPtr<ui::TextLabel>& name,
                       const SharedPtr<ui::Element>& buttons) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto middle = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto ends = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto layers = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto back = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto head = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!image || !middle || !row || !ends || !layers || !back || !head) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize({IconSize, IconSize});
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    middle.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    middle.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    const Result<void> steps[] = {
        image.Value()->SetStyleBrush(
            icon.IsNull()
                ? ui::StyleBrush::None()
                : ui::StyleBrush::Svg(icon, {IconSize, IconSize}, ui::ThemeSlot::Foreground)),
        middle.Value()->SetStyleBrush(ui::StyleBrush::None()),
        middle.Value()->SetPadding(NamePadding),
        middle.Value()->TryAddChild(name),
        row.Value()->TryAddSlot(image.Value(), {.rule = ui::StackSizeRule::Fill,
                                                .weight = 1.0f,
                                                .alignment = ui::StackAlignment::Center,
                                                .mainAlignment = ui::StackAlignment::Start}),
        row.Value()->TryAddSlot(buttons, {.alignment = ui::StackAlignment::Center}),
        ends.Value()->SetStyleBrush(ui::StyleBrush::None()),
        ends.Value()->SetPadding(RowPadding),
        ends.Value()->TryAddChild(row.Value()),
        layers.Value()->TryAddChild(middle.Value()),
        layers.Value()->TryAddChild(ends.Value()),
        back.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Title)),
        back.Value()->SetPadding({}),
        back.Value()->TryAddChild(layers.Value()),
        head.Value()->SetHeightOverride(HeadHeight),
        head.Value()->TryAddChild(back.Value()),
    };
    for (const Result<void>& step : steps) {
        if (!step) {
            return Made::Failure(step.Error());
        }
    }

    return Made::Success(Move(head.Value()));
}

} // namespace rocks::editor
