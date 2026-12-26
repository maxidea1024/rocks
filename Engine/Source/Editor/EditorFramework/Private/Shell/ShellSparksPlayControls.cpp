#include "ShellSparksPlayControls.h"

#include <EditorFramework/Commands/GenericCommandIds.h>

#include <ToolElements/ToolBars/ToolBar.h>
#include <UiCore/Element.h>

namespace rocks::editor {

bool IsInsideElement(const ui::Element& element, const ui::Element* owner) noexcept {
    for (const ui::Element* at = &element; at != nullptr && owner != nullptr; at = at->Parent()) {
        if (at == owner) {
            return true;
        }
    }

    return false;
}

StoppedControl FindStoppedControl(const ui::ToolBar& bar, const ui::Element& element) noexcept {
    for (usize index = 0; index < bar.BlockCount(); ++index) {
        const Optional<Guid>& command = bar.BlockAt(index)->command;
        if (command && IsInsideElement(element, bar.BlockElement(index))) {
            return *command == PlayWorldResumeCommand ? StoppedControl::Resume
                   : *command == PlayWorldStopCommand ? StoppedControl::Stop
                                                      : StoppedControl::None;
        }
    }

    return StoppedControl::None;
}

} // namespace rocks::editor
