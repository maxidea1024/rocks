#include <EditorBackend/WorldEditing/EditorWorldServices.h>

// 편집 World 서비스 등록 손잡이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4).
namespace rocks::editor {

EditorWorldServiceToken::EditorWorldServiceToken(EditorWorldServiceToken&& other) noexcept
    : services_(other.services_), handle_(other.handle_) {
    other.services_ = nullptr;
    other.handle_ = NoHandle;
}

EditorWorldServiceToken&
EditorWorldServiceToken::operator=(EditorWorldServiceToken&& other) noexcept {
    if (this != &other) {
        Reset();
        services_ = other.services_;
        handle_ = other.handle_;
        other.services_ = nullptr;
        other.handle_ = NoHandle;
    }

    return *this;
}

EditorWorldServiceToken::~EditorWorldServiceToken() noexcept {
    Reset();
}

void EditorWorldServiceToken::Reset() noexcept {
    if (services_ != nullptr) {
        EditorWorldServices* services = services_;
        services_ = nullptr;
        services->Release(handle_);
    }
}

} // namespace rocks::editor
