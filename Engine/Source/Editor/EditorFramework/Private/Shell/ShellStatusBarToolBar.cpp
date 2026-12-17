#include "ShellStatusBarToolBar.h"

namespace rocks::editor {

ShellStatusBarToolBar::ShellStatusBarToolBar(Allocator& allocator, MenuRegistry& registry,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : registry_(registry), toolBar_(allocator, registry, Move(shaper), false) {
}

Result<void> ShellStatusBarToolBar::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.StatusBar");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    auto registered =
        registry_.RegisterMenu(owner_, ShellStatusBarToolBarName, {.kind = MenuKind::ToolBar});
    if (!registered) {
        owner_.Reset();
    }

    return registered;
}

} // namespace rocks::editor
