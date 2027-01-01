#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialSelfCheckMenus.h"

#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ToolBarMenuCheck.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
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

bool CaptureIconMenu(ui::Element& root, const ui::VectorImageKey& icon, StringView capture,
                     const PanelSelfCheckContext& context) noexcept {
    ToolBarMenuCheck menu(context, ToolBarMenuCheck::FindCombo::CreateLambda(
                                       [&]() noexcept { return FindIconCombo(root, icon); }));
    return menu.Open() && context.capture.Execute(capture);
}

bool CaptureSettingsMenu(ui::Element& root, StringView capture,
                         const PanelSelfCheckContext& context) noexcept {
    ToolBarMenuCheck menu(context, ToolBarMenuCheck::FindCombo::CreateLambda(
                                       [&]() noexcept { return FindSettingsCombo(root); }));
    return menu.Open() && context.capture.Execute(capture);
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
