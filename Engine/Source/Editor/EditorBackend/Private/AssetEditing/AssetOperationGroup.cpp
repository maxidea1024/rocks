#include <EditorBackend/AssetEditing/AssetOperationGroup.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

AssetOperationGroup::AssetOperationGroup(AssetOperationGroup&& other) noexcept
    : session_(other.session_), generation_(other.generation_) {
    other.session_ = nullptr;
}

AssetOperationGroup& AssetOperationGroup::operator=(AssetOperationGroup&& other) noexcept {
    if (this != &other) {
        End();
        session_ = other.session_;
        generation_ = other.generation_;
        other.session_ = nullptr;
    }

    return *this;
}

AssetOperationGroup::~AssetOperationGroup() noexcept {
    End();
}

void AssetOperationGroup::End() noexcept {
    if (session_ != nullptr) {
        EditorAssetSession* session = session_;
        session_ = nullptr;
        session->EndGroup(generation_);
    }
}

} // namespace rocks::editor
