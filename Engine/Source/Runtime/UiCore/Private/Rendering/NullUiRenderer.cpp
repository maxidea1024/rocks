#include <UiCore/Rendering/NullUiRenderer.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::ui {

namespace {

// 캡처 결과는 RGBA8이다.
constexpr usize NullCaptureBytesPerPixel = 4;

bool PixelsMatch(const UiTextureDesc& desc, Span<const uint8> pixels) noexcept {
    const uint64 expected =
        static_cast<uint64>(desc.width) * desc.height * UiTextureBytesPerPixel(desc.format);
    return pixels.Size() == expected;
}

} // namespace

NullUiRenderer::NullUiRenderer(Allocator& allocator) noexcept
    : UiRenderer(allocator), allocator_(allocator), textures_(allocator), windows_(allocator),
      materials_(allocator), captures_(allocator), valueRequests_(allocator),
      contentMarks_(allocator) {
}

Result<UiWindowSurfaceId>
NullUiRenderer::CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept {
    if (desc.width == 0 || desc.height == 0) {
        return Result<UiWindowSurfaceId>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = windows_.TryAdd(desc);
    if (!added) {
        return Result<UiWindowSurfaceId>::Failure(added.Error());
    }

    return Result<UiWindowSurfaceId>::Success(UiWindowSurfaceId{added.Value()});
}

Result<void> NullUiRenderer::ResizeWindowSurface(UiWindowSurfaceId surface, uint32 width,
                                                 uint32 height) noexcept {
    auto* found = windows_.Find(surface.handle);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    found->width = width;
    found->height = height;
    return Result<void>::Success();
}

Result<void> NullUiRenderer::DestroyWindowSurface(UiWindowSurfaceId surface) noexcept {
    return windows_.TryRemove(surface.handle);
}

Result<UiTextureId> NullUiRenderer::CreateTexture(const UiTextureDesc& desc,
                                                  Span<const uint8> pixels) noexcept {
    if (desc.width == 0 || desc.height == 0 || desc.format == UiTextureFormat::External ||
        (!pixels.IsEmpty() && !PixelsMatch(desc, pixels)) ||
        (desc.trackInitialUpload && desc.usage != UiTextureUsage::Static) ||
        (desc.usage == UiTextureUsage::RenderTarget &&
         (!pixels.IsEmpty() || !IsUiRenderTargetFormat(desc.format)))) {
        return Result<UiTextureId>::Failure(ErrorCode::InvalidArgument);
    }

    return textures_.TryAdd(desc);
}

Result<void> NullUiRenderer::UpdateTexture(UiTextureId texture, Span<const uint8> pixels) noexcept {
    const auto* found = textures_.Find(texture);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->usage != UiTextureUsage::Dynamic || !PixelsMatch(*found, pixels)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto allowed = TakeUpdateFailure(); !allowed) {
        return allowed;
    }

    ++stats_.textureUpdates;
    stats_.textureUpdateBytes += pixels.Size();
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

Result<void> NullUiRenderer::UpdateTextureRegion(UiTextureId texture, const UiTextureRegion& region,
                                                 usize rowPitch,
                                                 Span<const uint8> pixels) noexcept {
    const auto* found = textures_.Find(texture);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto checked = CheckUiTextureRegion(*found, region, rowPitch, pixels.Size()); !checked) {
        return checked;
    }

    if (auto allowed = TakeUpdateFailure(); !allowed) {
        return allowed;
    }

    ++stats_.textureUpdates;
    ++stats_.textureRegionUpdates;
    stats_.textureUpdateBytes +=
        static_cast<uint64>(region.width) * region.height * UiTextureBytesPerPixel(found->format);
    lastRegion_ = region;
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

Result<void> NullUiRenderer::TakeUpdateFailure() noexcept {
    const ErrorCode error = nextUpdateError_;
    nextUpdateError_ = ErrorCode::None;
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> NullUiRenderer::ResizeRenderTarget(UiTextureId texture, uint32 width,
                                                uint32 height) noexcept {
    auto* found = textures_.Find(texture);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->usage != UiTextureUsage::RenderTarget || width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    found->width = width;
    found->height = height;
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

void NullUiRenderer::ReleaseTexture(UiTextureId texture) noexcept {
    (void)textures_.TryRemove(texture);
    for (usize index = 0; index < contentMarks_.Size(); ++index) {
        if (contentMarks_[index].texture == texture) {
            (void)contentMarks_.TryRemoveAtSwap(index);
            break;
        }
    }
}

void NullUiRenderer::NoteTextureContentChanged(UiTextureId texture) noexcept {
    if (!textures_.IsValid(texture)) {
        return;
    }

    ++textureContentRevision_;
    for (ContentMark& mark : contentMarks_) {
        if (mark.texture == texture) {
            mark.revision = textureContentRevision_;
            return;
        }
    }

    // 시험 렌더러다 — 목록을 늘리지 못하면 그 텍스처의 revision은 0으로 남는다(창은 다시 제출하지
    // 않는다).
    (void)contentMarks_.TryPushBack({texture, textureContentRevision_});
}

Result<void> NullUiRenderer::ApplyColorVision(const ColorVisionSettings&) noexcept {
    return Result<void>::Success();
}

Result<void> NullUiRenderer::ApplyHdrOutput(const UiHdrOutputSettings&) noexcept {
    return Result<void>::Success();
}

uint64 NullUiRenderer::TextureContentRevision() const noexcept {
    return textureContentRevision_;
}

uint64 NullUiRenderer::TextureContentRevision(UiTextureId texture) const noexcept {
    for (const ContentMark& mark : contentMarks_) {
        if (mark.texture == texture) {
            return mark.revision;
        }
    }

    return 0;
}

uint64 NullUiRenderer::MaterialContentRevision(UiMaterialId material) const noexcept {
    uint64 revision = 0;
    if (const MaterialShape* shape = materials_.Find(material)) {
        for (const UiTextureId texture : shape->textures) {
            revision = math::Max(revision, TextureContentRevision(texture));
        }
    }

    return revision;
}

Result<UiMaterialId> NullUiRenderer::CreateMaterial(const UiMaterialDesc& desc) noexcept {
    if (desc.textures.Size() < desc.referencedTextureCount) {
        return Result<UiMaterialId>::Failure(ErrorCode::InvalidArgument);
    }

    if (!lifetime_) {
        auto made = SharedPtr<UiRendererLifetime>::TryMake(allocator_);
        if (!made) {
            return Result<UiMaterialId>::Failure(made.Error());
        }

        lifetime_ = Move(made.Value());
    }

    MaterialShape shape(allocator_);
    shape.parameterCount = desc.parameters.Size();
    shape.referencedTextureCount = desc.referencedTextureCount;
    if (auto copied = shape.textures.TryAppend(desc.textures); !copied) {
        return Result<UiMaterialId>::Failure(copied.Error());
    }

    return materials_.TryAdd(Move(shape));
}

Result<void> NullUiRenderer::UpdateMaterial(UiMaterialId material,
                                            Span<const material::MaterialParameterInfo> parameters,
                                            Span<const UiTextureId> textures) noexcept {
    MaterialShape* shape = materials_.Find(material);
    if (shape == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (parameters.Size() != shape->parameterCount ||
        textures.Size() < shape->referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<UiTextureId> copy(allocator_);
    if (auto copied = copy.TryAppend(textures); !copied) {
        return copied;
    }

    shape->textures = Move(copy);
    if (!shape->pending) {
        shape->pending = true;
        ++pendingMaterials_;
    }

    ++stats_.materialUpdates;
    return Result<void>::Success();
}

void NullUiRenderer::ReleaseMaterial(UiMaterialId material) noexcept {
    // 보류 갱신은 버린다(41.12절 4항).
    if (const MaterialShape* shape = materials_.Find(material); shape && shape->pending) {
        --pendingMaterials_;
    }

    if (materials_.TryRemove(material) && material == defaultMaterial_) {
        defaultMaterial_ = NoUiMaterial;
    }
}

Result<void> NullUiRenderer::SetDefaultMaterial(UiMaterialId material) noexcept {
    if (material != NoUiMaterial && !materials_.IsValid(material)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    defaultMaterial_ = material;
    return Result<void>::Success();
}

bool NullUiRenderer::HasPendingMaterialUpdates() const noexcept {
    return pendingMaterials_ > 0;
}

WeakPtr<UiRendererLifetime> NullUiRenderer::LifetimeToken() const noexcept {
    return lifetime_;
}

Result<bool> NullUiRenderer::IsInitialUploadComplete(UiTextureId texture) const noexcept {
    const auto* desc = textures_.Find(texture);
    if (!desc) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    return desc->trackInitialUpload ? Result<bool>::Success(true)
                                    : Result<bool>::Failure(ErrorCode::InvalidArgument);
}

Result<UiTextureDesc> NullUiRenderer::DescribeTexture(UiTextureId texture) const noexcept {
    const auto* found = textures_.Find(texture);
    if (!found) {
        return Result<UiTextureDesc>::Failure(ErrorCode::NotFound);
    }

    return Result<UiTextureDesc>::Success(*found);
}

Result<void> NullUiRenderer::DrawWindows(UiDrawBuffer& buffer) noexcept {
    // 실제 렌더러와 같은 입력 검사를 한다: 모르는 대상은 NotFound다.
    for (const UiDrawTarget& target : buffer.Targets()) {
        if (!target.window.IsNull() && !windows_.IsValid(target.window.handle)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!target.renderTarget.IsNull()) {
            const UiTextureDesc* desc = textures_.Find(target.renderTarget);
            if (!desc) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (desc->usage != UiTextureUsage::RenderTarget || desc->width != target.width ||
                desc->height != target.height) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 모르는 표면 pass 대상은 그 pass만 건너뛴다(실제 렌더러가 import하지 못한 타깃을 건너뛰는 것과
    // 같다).
    for (const UiSurfacePass& pass : buffer.Passes()) {
        if (!textures_.IsValid(pass.target)) {
            ++stats_.passesSkipped;
            continue;
        }

        switch (pass.kind) {
        case UiSurfacePassKind::Retained:
        case UiSurfacePassKind::Scene:
            break;
        case UiSurfacePassKind::Blur:
            if (!textures_.IsValid(pass.source)) {
                ++stats_.passesSkipped;
            } else {
                ++stats_.blurPassesDrawn;
            }

            break;
        }
    }

    // 보류 갱신은 이 프레임과 함께 보낸 것으로 본다(실제 렌더러의 RecordWindows Flush).
    for (usize index = 0; pendingMaterials_ > 0 && index < materials_.SlotCount(); ++index) {
        if (MaterialShape* shape = materials_.FindAt(index); shape && shape->pending) {
            shape->pending = false;
            --pendingMaterials_;
        }
    }

    ++stats_.drawCalls;
    lastMaterialTime_ = buffer.MaterialTime();
    stats_.targetsDrawn += buffer.Targets().Size();
    stats_.passesDrawn += buffer.Passes().Size();
    stats_.packetsDrawn += buffer.Packets().Size();
    // 장면 packet은 기록하지 않고 게임 lane에서 부순다.
    for (UiScenePacket& packet : buffer.Packets()) {
        packet = UiScenePacket{};
    }

    return Result<void>::Success();
}

Result<uint64> NullUiRenderer::RequestCapture(UiTextureId target) noexcept {
    const auto* found = textures_.Find(target);
    if (!found || found->usage != UiTextureUsage::RenderTarget) {
        return Result<uint64>::Failure(found ? ErrorCode::InvalidArgument : ErrorCode::NotFound);
    }

    const Capture capture{++nextCapture_, found->width, found->height};
    if (auto added = captures_.TryPushBack(capture); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(capture.id);
}

Result<void> NullUiRenderer::WaitCapture(uint64 capture) noexcept {
    for (const Capture& pending : captures_) {
        if (pending.id == capture) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> NullUiRenderer::TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept {
    for (usize index = 0; index < captures_.Size(); ++index) {
        if (captures_[index].id != capture) {
            continue;
        }

        const usize bytes = static_cast<usize>(captures_[index].width) * captures_[index].height *
                            NullCaptureBytesPerPixel;
        if (auto resized = rgba.TryResize(bytes); !resized) {
            return resized;
        }

        for (uint8& value : rgba) {
            value = 0;
        }

        return captures_.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<uint64> NullUiRenderer::RequestMaterialValues(UiMaterialId material, uint32 width,
                                                     uint32 height) noexcept {
    if (!materials_.IsValid(material)) {
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (width == 0 || height == 0 || width > MaxMaterialValueSize ||
        height > MaxMaterialValueSize) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 id = ++nextValueRequest_;
    if (auto added = valueRequests_.TryPushBack({id, width, height}); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    ++stats_.materialValueRequests;
    return Result<uint64>::Success(id);
}

Result<void> NullUiRenderer::TakeMaterialValues(uint64 request,
                                                Array<LinearColor>& values) noexcept {
    for (usize index = 0; index < valueRequests_.Size(); ++index) {
        const ValueRequest found = valueRequests_[index];
        if (found.id != request) {
            continue;
        }

        if (materialValueState_ == ErrorCode::NotReady) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (auto removed = valueRequests_.TryRemoveAt(index); !removed) {
            return removed;
        }

        if (materialValueState_ != ErrorCode::None) {
            return Result<void>::Failure(materialValueState_);
        }

        if (auto resized = values.TryResize(static_cast<usize>(found.width) * found.height);
            !resized) {
            return resized;
        }

        for (LinearColor& value : values) {
            value = materialValue_;
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void NullUiRenderer::CancelMaterialValues(uint64 request) noexcept {
    for (usize index = 0; index < valueRequests_.Size(); ++index) {
        if (valueRequests_[index].id == request) {
            (void)valueRequests_.TryRemoveAt(index);
            return;
        }
    }
}

usize NullUiRenderer::LiveMaterialValueRequests() const noexcept {
    return valueRequests_.Size();
}

void NullUiRenderer::SetMaterialValue(const LinearColor& value, ErrorCode state) noexcept {
    materialValue_ = value;
    materialValueState_ = state;
}

Result<void> NullUiRenderer::Flush() noexcept {
    return Result<void>::Success();
}

usize NullUiRenderer::LiveTextures() const noexcept {
    return textures_.Size();
}

usize NullUiRenderer::LiveWindowSurfaces() const noexcept {
    return windows_.Size();
}

usize NullUiRenderer::LiveMaterials() const noexcept {
    return materials_.Size();
}

UiMaterialId NullUiRenderer::DefaultMaterial() const noexcept {
    return defaultMaterial_;
}

const NullUiRenderer::Stats& NullUiRenderer::Statistics() const noexcept {
    return stats_;
}

} // namespace rocks::ui
