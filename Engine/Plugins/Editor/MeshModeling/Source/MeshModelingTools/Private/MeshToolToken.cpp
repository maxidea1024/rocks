#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolToken.h>

namespace rocks::editor {

MeshToolToken::MeshToolToken(MeshToolToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

MeshToolToken& MeshToolToken::operator=(MeshToolToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

MeshToolToken::~MeshToolToken() noexcept {
    Reset();
}

void MeshToolToken::Reset() noexcept {
    if (registry_ != nullptr) {
        MeshToolRegistry* registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
    }
}

} // namespace rocks::editor
