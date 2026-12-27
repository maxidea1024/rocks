#include "MaterialCheckGrid.h"

#include <Localization/TextContext.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/Element.h>

namespace rocks::editor {

ui::PropertyGrid* FindCheckGrid(ui::Element& root) noexcept {
    if (auto* grid = ui::ElementCast<ui::PropertyGrid>(&root); grid != nullptr) {
        return grid;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::PropertyGrid* found = child != nullptr ? FindCheckGrid(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

uint64 FindCheckRow(const ui::PropertyGridSource& source, uint64 parent, StringView name) noexcept {
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        ui::PropertyGridItem item;
        if (!source.Describe(key, item)) {
            continue;
        }

        auto shown = ResolveText(item.displayName.text, TextContextSnapshot::Source());
        if (shown && shown.Value().value.View() == name) {
            return key;
        }

        if (const uint64 found = FindCheckRow(source, key, name); found != 0) {
            return found;
        }
    }

    return 0;
}

} // namespace rocks::editor
