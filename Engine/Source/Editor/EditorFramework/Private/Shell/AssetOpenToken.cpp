#include <EditorFramework/Shell/AssetOpenRegistry.h>
#include <EditorFramework/Shell/AssetOpenToken.h>

namespace rocks::editor {

AssetOpenToken::AssetOpenToken(AssetOpenToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

AssetOpenToken& AssetOpenToken::operator=(AssetOpenToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

AssetOpenToken::~AssetOpenToken() noexcept {
    Reset();
}

void AssetOpenToken::Reset() noexcept {
    if (registry_ != nullptr) {
        AssetOpenRegistry* registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
    }
}

} // namespace rocks::editor
