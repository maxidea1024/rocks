#include "MaterialNodeTextureAccess.h"

#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks::editor {

namespace {

class ShellNodeTextureAccess final : public MaterialNodeTextureAccess {
public:
    explicit ShellNodeTextureAccess(ShellTexturePreview& textures) noexcept : textures_(textures) {
    }

    Result<void> Acquire(AssetId texture) noexcept override {
        return textures_.Acquire(texture);
    }

    void Release(AssetId texture) noexcept override {
        textures_.Release(texture);
    }

    MaterialNodeTextureReading Read(AssetId texture) const noexcept override {
        TextureRenderInfo info;
        if (!textures_.Find(texture, info)) {
            return {};
        }

        switch (info.state) {
        case TextureRenderState::Ready:
            return {.state = MaterialNodeTextureState::Ready,
                    .handle = info.handle,
                    .baseMip = info.baseMip};
        case TextureRenderState::Failed:
        case TextureRenderState::CpuPlaceholder:
            // CPU 전용 텍스처는 올라오지 않는다.
            return {.state = MaterialNodeTextureState::Failed};
        case TextureRenderState::Loading:
        case TextureRenderState::Uploading:
            break;
        }

        return {};
    }

    Result<ui::UiTextureId> Share(AssetId texture) noexcept override {
        return textures_.ShareTexture(texture);
    }

    void Unshare(ui::UiTextureId texture) noexcept override {
        textures_.UnshareTexture(texture);
    }

private:
    ShellTexturePreview& textures_;
};

} // namespace

Result<SharedPtr<MaterialNodeTextureAccess>>
MakeShellNodeTextureAccess(Allocator& allocator, ShellTexturePreview& textures) noexcept {
    auto made = SharedPtr<ShellNodeTextureAccess>::TryMake(allocator, textures);
    if (!made) {
        return Result<SharedPtr<MaterialNodeTextureAccess>>::Failure(made.Error());
    }

    return Result<SharedPtr<MaterialNodeTextureAccess>>::Success(
        SharedPtr<MaterialNodeTextureAccess>(Move(made.Value())));
}

} // namespace rocks::editor
