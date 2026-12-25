#include <EditorFramework/Thumbnails/AssetThumbnailToken.h>

#include <EditorFramework/Thumbnails/AssetThumbnailService.h>

namespace rocks::editor {

AssetThumbnailToken::AssetThumbnailToken(AssetThumbnailToken&& other) noexcept
    : link_(Move(other.link_)), handle_(other.handle_), asset_(other.asset_) {
    other.handle_ = 0;
    other.asset_ = AssetId{};
}

AssetThumbnailToken& AssetThumbnailToken::operator=(AssetThumbnailToken&& other) noexcept {
    if (this != &other) {
        Reset();
        link_ = Move(other.link_);
        handle_ = other.handle_;
        asset_ = other.asset_;
        other.handle_ = 0;
        other.asset_ = AssetId{};
    }

    return *this;
}

AssetThumbnailToken::~AssetThumbnailToken() noexcept {
    Reset();
}

void AssetThumbnailToken::Reset() noexcept {
    if (link_ && link_->service != nullptr) {
        link_->service->Release(handle_);
    }

    link_.Reset();
    handle_ = 0;
    asset_ = AssetId{};
}

} // namespace rocks::editor
