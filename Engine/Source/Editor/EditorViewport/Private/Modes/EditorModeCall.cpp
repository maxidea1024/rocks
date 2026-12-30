#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>

namespace rocks::editor {

EditorModeCall::EditorModeCall(EditorModeManager& modes) noexcept
    : modes_(modes), mode_(modes.Active()) {
    ++modes_.calls_;
}

EditorModeCall::~EditorModeCall() noexcept {
    --modes_.calls_;
    if (modes_.calls_ == 0) {
        modes_.ApplyPending();
    }
}

} // namespace rocks::editor
