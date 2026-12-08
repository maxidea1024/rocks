#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

AssetWriteScope::AssetWriteScope(AssetWriteScope&& other) noexcept
    : session_(other.session_), generation_(other.generation_) {
    other.session_ = nullptr;
}

AssetWriteScope& AssetWriteScope::operator=(AssetWriteScope&& other) noexcept {
    if (this != &other) {
        End();
        session_ = other.session_;
        generation_ = other.generation_;
        other.session_ = nullptr;
    }

    return *this;
}

AssetWriteScope::~AssetWriteScope() noexcept {
    End();
}

const AssetDatabaseLock& AssetWriteScope::Lock() const noexcept {
    return session_->lock_;
}

void AssetWriteScope::End() noexcept {
    if (session_ != nullptr) {
        EditorAssetSession* session = session_;
        session_ = nullptr;
        session->EndWrite(generation_);
    }
}

} // namespace rocks::editor
