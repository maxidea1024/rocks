#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialSelfCheckMenus.h"

#include <Core/Text/String.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace {

// root 아래(깊이 우선)에서 matches(블록)가 참인 첫 콤보다.
template <class Matches>
ui::ToolBarComboButton* FindToolBarCombo(ui::Element& root, const Matches& matches) noexcept {
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root);
        combo != nullptr && combo->Block() != nullptr && matches(*combo->Block())) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::ToolBarComboButton* found =
            child != nullptr ? FindToolBarCombo(*child, matches) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// root 아래(깊이 우선)에서 바로 앞에 글 칸이 있는 첫 메뉴 단추다. 검색 칸의 단추를 고르지 않게
// 목록의 행 안(isInList)만 본다.
ui::MenuAnchor* FindRowTextMenu(ui::Element& root, bool isInList) noexcept {
    const bool isInside = isInList || ui::ElementCast<ui::ListView>(&root) != nullptr;
    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        if (child == nullptr) {
            continue;
        }

        auto* anchor = ui::ElementCast<ui::MenuAnchor>(child);
        if (isInside && anchor != nullptr && index != 0 &&
            ui::ElementCast<ui::EditableTextBox>(root.ChildAt(index - 1)) != nullptr) {
            return anchor;
        }

        if (ui::MenuAnchor* found = FindRowTextMenu(*child, isInside); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// combo가 폭이 모자라 넘침 메뉴로 들어간 툴바다(보이면 null).
ui::ToolBar* FindOverflowingToolBar(ui::ToolBarComboButton& combo) noexcept {
    ui::ToolBar* bar = nullptr;
    for (ui::Element* parent = combo.Parent(); bar == nullptr && parent != nullptr;
         parent = parent->Parent()) {
        bar = ui::ElementCast<ui::ToolBar>(parent);
    }

    if (bar == nullptr) {
        return nullptr;
    }

    for (usize index = 0; index < bar->BlockCount(); ++index) {
        if (bar->BlockElement(index) == &combo && bar->IsBlockClipped(index)) {
            return bar;
        }
    }

    return nullptr;
}

// root 아래에서 아이콘이 icon인 하위 메뉴 줄을 찾는다.
ui::MenuRow* FindIconRow(ui::Element& root, const ui::VectorImageKey& icon) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&root);
        row != nullptr && row->HasSubMenu() && row->Icon() == icon) {
        return row;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::MenuRow* found = child != nullptr ? FindIconRow(*child, icon) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 넘침 메뉴에서 findRow(메뉴 내용)가 찾은 하위 메뉴까지 펼쳐 캡처한다.
template <class FindRow>
bool CaptureOverflowMenu(ui::ToolBar& bar, const FindRow& findRow, StringView capture,
                         const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* overflow = bar.OverflowButton();
    if (overflow == nullptr || !overflow->Open()) {
        return false;
    }

    ui::MenuRow* row = context.drawFrames.Execute() && overflow->MenuContent() != nullptr
                           ? findRow(*overflow->MenuContent())
                           : nullptr;
    const bool shown = row != nullptr && !row->LabelText().IsEmpty() && row->Open() &&
                       context.drawFrames.Execute() && row->IsOpen() &&
                       context.capture.Execute(capture);
    overflow->Close();
    return shown;
}

} // namespace

ui::Element& FindWindowRoot(ui::Element& element) noexcept {
    ui::Element* root = &element;
    while (root->Parent() != nullptr) {
        root = root->Parent();
    }

    return *root;
}

ui::ToolBarComboButton* FindIconCombo(ui::Element& root, const ui::VectorImageKey& icon) noexcept {
    return FindToolBarCombo(root,
                            [&icon](const auto& block) noexcept { return block.icon == icon; });
}

ui::ToolBarComboButton* FindSettingsCombo(ui::Element& root) noexcept {
    return FindToolBarCombo(root, [](const auto& block) noexcept { return block.settings; });
}

bool CaptureComboMenu(ui::ToolBarComboButton* combo, StringView capture,
                      const PanelSelfCheckContext& context) noexcept {
    if (combo == nullptr || !combo->Open()) {
        return false;
    }

    const bool shown = context.drawFrames.Execute() && combo->MenuContent() != nullptr &&
                       context.capture.Execute(capture);
    combo->Close();
    return shown;
}

bool CaptureIconMenu(ui::Element& root, const ui::VectorImageKey& icon, StringView capture,
                     const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* combo = FindIconCombo(root, icon);
    ui::ToolBar* bar = combo != nullptr ? FindOverflowingToolBar(*combo) : nullptr;
    const auto findRow = [&icon](ui::Element& menu) noexcept { return FindIconRow(menu, icon); };
    return bar != nullptr ? CaptureOverflowMenu(*bar, findRow, capture, context)
                          : CaptureComboMenu(combo, capture, context);
}

bool CaptureSettingsMenu(Allocator& allocator, ui::Element& root, StringView capture,
                         const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* combo = FindSettingsCombo(root);
    ui::ToolBar* bar = combo != nullptr ? FindOverflowingToolBar(*combo) : nullptr;
    if (bar == nullptr) {
        return CaptureComboMenu(combo, capture, context);
    }

    // 넘침 메뉴에서 옵션 콤보는 아이콘 없이 이름만 있는 줄이다.
    String label(allocator);
    if (!root.ResolveDisplayText(combo->Block()->OverflowLabel(), label)) {
        return false;
    }

    const auto findRow = [&label](ui::Element& menu) noexcept {
        return FindMenuRow(&menu, label.View());
    };
    return CaptureOverflowMenu(*bar, findRow, capture, context);
}

ui::MenuRow* FindMenuRow(ui::Element* root, StringView label) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::MenuRow* found = FindMenuRow(root->ChildAt(index), label); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

ui::MenuAnchor* FindTextMenu(ui::Element& root) noexcept {
    return FindRowTextMenu(root, false);
}

bool CaptureTextMenu(ui::MenuAnchor* anchor, StringView capture,
                     const PanelSelfCheckContext& context) noexcept {
    if (anchor == nullptr || !anchor->Open()) {
        return false;
    }

    const bool shown =
        context.drawFrames.Execute() && anchor->IsOpen() && context.capture.Execute(capture);
    anchor->Close();
    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
