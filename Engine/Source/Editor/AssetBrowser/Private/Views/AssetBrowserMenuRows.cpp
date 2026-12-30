#include "AssetBrowserMenuRows.h"

#include <UiFramework/Menus/MenuRow.h>

namespace rocks::editor {

ui::MenuRow* FindAssetBrowserMenuRow(ui::Element& root, StringView label) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&root); row && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (ui::MenuRow* found = FindAssetBrowserMenuRow(*root.ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
