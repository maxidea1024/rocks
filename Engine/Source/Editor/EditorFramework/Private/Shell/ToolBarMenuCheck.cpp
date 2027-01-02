#include <EditorFramework/Shell/ToolBarMenuCheck.h>

#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace tool_bar_menu_check_file {

namespace {

// 넘침 메뉴로 들어간 콤보의 자리다.
struct OverflowedCombo {
    // null이면 콤보가 툴바에 보인다.
    ui::ToolBar* bar = nullptr;
    // 넘침 메뉴의 하위 메뉴 줄 가운데 몇 번째인지다.
    usize row = 0;
};

OverflowedCombo FindOverflowed(ui::ToolBarComboButton& combo) noexcept {
    ui::ToolBar* bar = nullptr;
    for (ui::Element* parent = combo.Parent(); bar == nullptr && parent != nullptr;
         parent = parent->Parent()) {
        bar = ui::ElementCast<ui::ToolBar>(parent);
    }

    // 넘침 메뉴는 잘린 콤보마다 하위 메뉴 줄 하나를 차례로 넣는다. 넘침 메뉴에 넣지 않는 콤보와
    // 숨은 콤보는 뺀다(ToolBar::FillOverflowMenu).
    usize row = 0;
    const usize count = bar != nullptr ? bar->BlockCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const ui::ToolBarBlock* const block = bar->BlockAt(index);
        if (!bar->IsBlockClipped(index) || !block->resize.appearsInOverflow ||
            block->kind != ui::ToolBarBlockKind::ComboButton ||
            (block->isVisible.IsBound() && !block->isVisible.Execute())) {
            continue;
        }

        if (block == combo.Block()) {
            return {bar, row};
        }

        ++row;
    }

    return {};
}

// root 아래(깊이 우선)의 하위 메뉴 줄 가운데 remaining번째다. 지나간 줄만큼 remaining을 줄인다.
ui::MenuRow* FindSubMenuRow(ui::Element& root, usize& remaining) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&root); row != nullptr && row->HasSubMenu()) {
        if (remaining == 0) {
            return row;
        }

        --remaining;
        return nullptr;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        if (ui::MenuRow* row = child != nullptr ? FindSubMenuRow(*child, remaining) : nullptr;
            row != nullptr) {
            return row;
        }
    }

    return nullptr;
}

bool IsBlank(StringView text) noexcept {
    for (const char letter : text) {
        if (letter != ' ') {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace tool_bar_menu_check_file

using namespace tool_bar_menu_check_file;

ToolBarMenuCheck::ToolBarMenuCheck(const PanelSelfCheckContext& context,
                                   FindCombo&& findCombo) noexcept
    : context_(context), findCombo_(Move(findCombo)) {
}

ToolBarMenuCheck::~ToolBarMenuCheck() noexcept {
    Close();
}

bool ToolBarMenuCheck::Open() noexcept {
    ui::ToolBarComboButton* const combo = findCombo_.Execute();
    if (combo == nullptr) {
        return false;
    }

    if (ui::ToolBar* const bar = FindOverflowed(*combo).bar; bar != nullptr) {
        ui::ToolBarComboButton* const overflow = bar->OverflowButton();
        if (overflow == nullptr || !overflow->Open() || !context_.drawFrames.Execute()) {
            return false;
        }
    }

    ui::MenuAnchor* const anchor = Anchor();
    if (anchor == nullptr) {
        return false;
    }

    // 이름 없는 줄은 사람이 고를 수 없다.
    if (const auto* row = ui::ElementCast<ui::MenuRow>(anchor);
        row != nullptr && IsBlank(row->LabelText())) {
        return false;
    }

    return anchor->Open() && context_.drawFrames.Execute() && Content() != nullptr;
}

ui::Element* ToolBarMenuCheck::Content() const noexcept {
    ui::MenuAnchor* const anchor = Anchor();
    return anchor != nullptr && anchor->IsOpen() ? anchor->MenuContent() : nullptr;
}

void ToolBarMenuCheck::Close() noexcept {
    ui::ToolBarComboButton* const combo = findCombo_.Execute();
    if (combo == nullptr) {
        return;
    }

    ui::ToolBar* const bar = FindOverflowed(*combo).bar;
    if (ui::ToolBarComboButton* const overflow = bar != nullptr ? bar->OverflowButton() : nullptr;
        overflow != nullptr) {
        overflow->Close();
    }

    combo->Close();
}

ui::MenuAnchor* ToolBarMenuCheck::Anchor() const noexcept {
    ui::ToolBarComboButton* const combo = findCombo_.Execute();
    if (combo == nullptr) {
        return nullptr;
    }

    OverflowedCombo overflowed = FindOverflowed(*combo);
    if (overflowed.bar == nullptr) {
        return combo;
    }

    const ui::ToolBarComboButton* const overflow = overflowed.bar->OverflowButton();
    ui::Element* const menu =
        overflow != nullptr && overflow->IsOpen() ? overflow->MenuContent() : nullptr;
    return menu != nullptr ? FindSubMenuRow(*menu, overflowed.row) : nullptr;
}

} // namespace rocks::editor
