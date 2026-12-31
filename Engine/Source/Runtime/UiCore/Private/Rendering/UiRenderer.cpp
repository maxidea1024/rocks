#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

Result<void> CheckUiTextureRegion(const UiTextureDesc& desc, const UiTextureRegion& region,
                                  usize rowPitch, usize pixelBytes) noexcept {
    const uint32 bytesPerPixel = UiTextureBytesPerPixel(desc.format);
    if (desc.usage != UiTextureUsage::Dynamic || bytesPerPixel == 0 || region.width == 0 ||
        region.height == 0 || region.x > desc.width || region.width > desc.width - region.x ||
        region.y > desc.height || region.height > desc.height - region.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize rowBytes = static_cast<usize>(region.width) * bytesPerPixel;
    if (rowPitch < rowBytes || pixelBytes < rowBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 곱이 넘치지 않도록 나눗셈으로 견준다.
    const usize fullRows = region.height - 1;
    if (fullRows > 0 && rowPitch > (pixelBytes - rowBytes) / fullRows) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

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

void UiRenderer::NoteDroppedTargets(usize) noexcept {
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

uint64 UiRenderer::MaterialContentRevision(UiMaterialId) const noexcept {
    return 0;
}

WeakPtr<UiRendererLifetime> UiRenderer::LifetimeToken() const noexcept {
    return {};
}

Result<void> UiRenderer::SetColorVision(const ColorVisionSettings& settings) noexcept {
    auto normalized = NormalizeColorVision(settings);
    if (!normalized) {
        return Result<void>::Failure(normalized.Error());
    }

    if (normalized.Value() == colorVision_) {
        return Result<void>::Success();
    }

    if (auto applied = ApplyColorVision(normalized.Value()); !applied) {
        return applied;
    }

    colorVision_ = normalized.Value();
    ++outputRevision_;
    return Result<void>::Success();
}

const ColorVisionSettings& UiRenderer::ColorVision() const noexcept {
    return colorVision_;
}

Result<void> UiRenderer::SetHdrOutput(const UiHdrOutputSettings& settings) noexcept {
    auto normalized = NormalizeUiHdrOutput(settings);
    if (!normalized) {
        return Result<void>::Failure(normalized.Error());
    }

    if (normalized.Value() == hdrOutput_) {
        return Result<void>::Success();
    }

    if (auto applied = ApplyHdrOutput(normalized.Value()); !applied) {
        return applied;
    }

    hdrOutput_ = normalized.Value();
    ++outputRevision_;
    return Result<void>::Success();
}

const UiHdrOutputSettings& UiRenderer::HdrOutput() const noexcept {
    return hdrOutput_;
}

uint64 UiRenderer::OutputRevision() const noexcept {
    return outputRevision_;
}

Result<uint64> UiRenderer::RequestMaterialValues(UiMaterialId, uint32, uint32) noexcept {
    return Result<uint64>::Failure(ErrorCode::Unsupported);
}

Result<void> UiRenderer::TakeMaterialValues(uint64, Array<LinearColor>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void UiRenderer::CancelMaterialValues(uint64) noexcept {
}

Result<void> UiRenderer::ApplyColorVision(const ColorVisionSettings&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> UiRenderer::ApplyHdrOutput(const UiHdrOutputSettings&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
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
