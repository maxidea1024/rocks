#include "GraphTipBox.h"

#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace graph_tip_box {

using Made = Result<SharedPtr<ui::Element>>;

// 아이콘과 글의 사이다(px).
constexpr float IconGap = 6.0f;

} // namespace graph_tip_box

Result<SharedPtr<ui::Element>> MakeGraphTipLine(Allocator& allocator,
                                                const SharedPtr<ui::TextShaper>& shaper,
                                                const ui::StyleBrush& icon, const Text& text,
                                                float textSize) noexcept {
    using namespace graph_tip_box;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!row || !frame) {
        return Made::Failure(!row ? row.Error() : frame.Error());
    }

    if (auto brushed = frame.Value()->SetStyleBrush(icon); !brushed) {
        return Made::Failure(brushed.Error());
    }

    frame.Value()->SetDesiredSize(ui::icons::Icon16);
    auto label = ui::MakePlainLabel(allocator, shaper, text, textSize);
    if (!label) {
        return Made::Failure(label.Error());
    }

    ui::StackSlot iconSlot;
    iconSlot.alignment = ui::StackAlignment::Center;
    ui::StackSlot labelSlot;
    labelSlot.alignment = ui::StackAlignment::Center;
    labelSlot.before = IconGap;
    Result<void> added = row.Value()->TryAddSlot(frame.Value(), iconSlot);
    if (added) {
        added = row.Value()->TryAddSlot(label.Value(), labelSlot);
    }

    return added ? Made::Success(SharedPtr<ui::Element>(Move(row.Value())))
                 : Made::Failure(added.Error());
}

Result<SharedPtr<ui::Element>> MakeGraphTipBox(Allocator& allocator,
                                               const SharedPtr<ui::Element>& content) noexcept {
    using namespace graph_tip_box;
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator, allocator);
    if (!tip) {
        return Made::Failure(tip.Error());
    }

    if (auto constructed = tip.Value()->Construct({.content = content}); !constructed) {
        return Made::Failure(constructed.Error());
    }

    tip.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

} // namespace rocks::editor
