#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>

namespace rocks::editor {

EditorModeToken::EditorModeToken(EditorModeToken&& other) noexcept
    : modes_(other.modes_), handle_(other.handle_) {
    other.modes_ = nullptr;
    other.handle_ = 0;
}

EditorModeToken& EditorModeToken::operator=(EditorModeToken&& other) noexcept {
    if (this != &other) {
        Reset();
        modes_ = other.modes_;
        handle_ = other.handle_;
        other.modes_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

EditorModeToken::~EditorModeToken() noexcept {
    Reset();
}

void EditorModeToken::Reset() noexcept {
    if (modes_ != nullptr) {
        EditorModeManager* modes = modes_;
        modes_ = nullptr;
        modes->Release(handle_);
    }
}

} // namespace rocks::editor
