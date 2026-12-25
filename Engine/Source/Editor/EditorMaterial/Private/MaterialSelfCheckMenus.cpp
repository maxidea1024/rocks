#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialSelfCheckMenus.h"

#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Element.h>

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

} // namespace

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

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
