#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorExtensionRegistry.h"

#include <EditorMesh/MeshEditorExtensionToken.h>

namespace rocks::editor {

MeshEditorExtensionToken::MeshEditorExtensionToken(MeshEditorExtensionToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

MeshEditorExtensionToken&
MeshEditorExtensionToken::operator=(MeshEditorExtensionToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

MeshEditorExtensionToken::~MeshEditorExtensionToken() noexcept {
    Reset();
}

void MeshEditorExtensionToken::Reset() noexcept {
    if (registry_ != nullptr) {
        MeshEditorExtensionRegistry* const registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
