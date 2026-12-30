#include <EditorBackend/AssetEditing/AssetPreSaveToken.h>

#include <EditorBackend/AssetEditing/AssetPreSaveHooks.h>

namespace rocks::editor {

AssetPreSaveToken::AssetPreSaveToken(AssetPreSaveToken&& other) noexcept
    : hooks_(other.hooks_), handle_(other.handle_) {
    other.hooks_ = nullptr;
    other.handle_ = 0;
}

AssetPreSaveToken& AssetPreSaveToken::operator=(AssetPreSaveToken&& other) noexcept {
    if (this != &other) {
        Reset();
        hooks_ = other.hooks_;
        handle_ = other.handle_;
        other.hooks_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

AssetPreSaveToken::~AssetPreSaveToken() noexcept {
    Reset();
}

void AssetPreSaveToken::Reset() noexcept {
    if (hooks_ != nullptr) {
        AssetPreSaveHooks* hooks = hooks_;
        hooks_ = nullptr;
        hooks->Release(handle_);
    }
}

} // namespace rocks::editor
