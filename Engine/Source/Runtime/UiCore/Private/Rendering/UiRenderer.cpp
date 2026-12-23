#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

UiRenderer::UiRenderer(Allocator& allocator) noexcept : buffer_(allocator) {
}

bool UiRenderer::IsDeviceLost() const noexcept {
    return false;
}

double UiRenderer::LastDrawWaitMilliseconds() const noexcept {
    return 0.0;
}

uint64 UiRenderer::DroppedTargetCount() const noexcept {
    return 0;
}

Result<bool> UiRenderer::IsInitialUploadComplete(UiTextureId) const noexcept {
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

Result<UiMaterialId> UiRenderer::CreateMaterial(const UiMaterialDesc&) noexcept {
    return Result<UiMaterialId>::Failure(ErrorCode::Unsupported);
}

Result<void> UiRenderer::UpdateMaterial(UiMaterialId, Span<const material::MaterialParameterInfo>,
                                        Span<const UiTextureId>) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void UiRenderer::ReleaseMaterial(UiMaterialId) noexcept {
}

Result<void> UiRenderer::SetDefaultMaterial(UiMaterialId) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool UiRenderer::HasPendingMaterialUpdates() const noexcept {
    return false;
}

void UiRenderer::NoteTextureContentChanged(UiTextureId) noexcept {
}

uint64 UiRenderer::TextureContentRevision() const noexcept {
    return 0;
}

uint64 UiRenderer::TextureContentRevision(UiTextureId) const noexcept {
    return 0;
}

WeakPtr<UiRendererLifetime> UiRenderer::LifetimeToken() const noexcept {
    return {};
}

Result<UiTextureId> UiRenderer::CreateRenderTarget(uint32 width, uint32 height,
                                                   UiTextureSampling sampling,
                                                   UiTargetBlendSpace blendSpace) noexcept {
    UiTextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = UiRenderTargetFormat(blendSpace);
    desc.usage = UiTextureUsage::RenderTarget;
    desc.sampling = sampling;
    return CreateTexture(desc, {});
}

Result<UiDrawBuffer*> UiRenderer::AcquireDrawBuffer() noexcept {
    if (acquired_) {
        return Result<UiDrawBuffer*>::Failure(ErrorCode::Busy);
    }

    acquired_ = true;
    buffer_.Clear();
    return Result<UiDrawBuffer*>::Success(&buffer_);
}

void UiRenderer::ReleaseDrawBuffer(UiDrawBuffer& buffer) noexcept {
    if (&buffer == &buffer_) {
        buffer_.Clear();
        acquired_ = false;
    }
}

} // namespace rocks::ui
