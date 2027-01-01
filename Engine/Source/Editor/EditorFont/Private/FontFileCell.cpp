#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFileCell.h"

#include <Inspector/InspectorLayoutBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

Result<SharedPtr<ui::Element>>
MakeFontFileCell(Allocator& allocator, const InspectorRowUi& ui, const Text& name,
                 const Text& toolTip, Span<const SharedPtr<ui::Button>> buttons) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, name, ui.fontSize);
    if (!row || !label) {
        return Made::Failure(!row ? row.Error() : label.Error());
    }

    // 줄여 보일 때도 도움말은 이름이 아니라 전체 경로다.
    Result<void> ready = ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize);
    if (ready) {
        ready = label.Value()->SetFullTextToolTip(false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*label.Value(), allocator, ui.shaper, toolTip);
    }

    if (ready) {
        ready = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.xxSmall);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(label.Value()),
            {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    for (usize at = 0; ready && at < buttons.Size(); ++at) {
        ready = row.Value()->TryAddSlot(SharedPtr<ui::Element>(buttons[at]),
                                        {.alignment = ui::StackAlignment::Center});
    }

    return ready ? Made::Success(SharedPtr<ui::Element>(row.Value()))
                 : Made::Failure(ready.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
