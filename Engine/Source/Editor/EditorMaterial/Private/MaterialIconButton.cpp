#include "MaterialIconButton.h"

#include <Core/Move.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

Result<SharedPtr<ui::Button>> MakeMaterialIconButton(Allocator& allocator,
                                                     const SharedPtr<ui::TextShaper>& shaper,
                                                     ui::VectorImageKey icon, const Text& toolTip,
                                                     Delegate<void()>&& onClicked) noexcept {
    return ui::MakeIconButton(allocator, shaper, icon, toolTip, Move(onClicked));
}

} // namespace rocks::editor
