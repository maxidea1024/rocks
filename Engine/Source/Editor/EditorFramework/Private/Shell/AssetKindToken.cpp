#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetKindToken.h>

namespace rocks::editor {

AssetKindToken::AssetKindToken(AssetKindToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

AssetKindToken& AssetKindToken::operator=(AssetKindToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

AssetKindToken::~AssetKindToken() noexcept {
    Reset();
}

void AssetKindToken::Reset() noexcept {
    if (registry_ != nullptr) {
        AssetKindRegistry* registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
    }
}

} // namespace rocks::editor
