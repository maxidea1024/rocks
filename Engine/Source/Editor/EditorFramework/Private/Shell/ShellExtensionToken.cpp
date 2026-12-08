#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

ShellExtensionToken::ShellExtensionToken(ShellExtensionToken&& other) noexcept
    : extensions_(other.extensions_), handle_(other.handle_) {
    other.extensions_ = nullptr;
    other.handle_ = 0;
}

ShellExtensionToken& ShellExtensionToken::operator=(ShellExtensionToken&& other) noexcept {
    if (this != &other) {
        Reset();
        extensions_ = other.extensions_;
        handle_ = other.handle_;
        other.extensions_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

ShellExtensionToken::~ShellExtensionToken() noexcept {
    Reset();
}

void ShellExtensionToken::Reset() noexcept {
    if (extensions_ != nullptr) {
        ShellExtensions* extensions = extensions_;
        extensions_ = nullptr;
        extensions->Release(handle_);
    }
}

} // namespace rocks::editor
