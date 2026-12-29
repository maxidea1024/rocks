#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>

#include <Platform/Atomics.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>

namespace rocks {

namespace {

// 다음 저장소 번호다(0은 쓰지 않는다 — 비어 있는 RuntimeRenderTargetId).
platform::Atomic<uint32> nextRuntimeRenderTargetStore{1};

} // namespace

RuntimeRenderTargetStore::RuntimeRenderTargetStore(Allocator& allocator) noexcept
    : storeId_(nextRuntimeRenderTargetStore.FetchAdd<platform::MemoryOrder::Relaxed>(1)),
      records_(allocator) {
}

Result<RuntimeRenderTargetId>
RuntimeRenderTargetStore::Create(const RenderTargetTextureDesc& desc) noexcept {
    using Created = Result<RuntimeRenderTargetId>;
    graphics::SamplerDesc sampler;
    if (CheckRenderTargetDesc(desc) != RenderTargetTextureIssue::None ||
        !MakePlatformSampler(desc.sampler, sampler)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto slot = records_.TryEmplace();
    if (!slot) {
        return Created::Failure(slot.Error());
    }

    Record& record = records_[slot.Value()];
    record.desc = desc;
    if (desc.dimension == TextureDimension::TextureCube ||
        desc.dimension == TextureDimension::Volume) {
        record.desc.sampler.addressU = TextureAddress::Clamp;
        record.desc.sampler.addressV = TextureAddress::Clamp;
        record.desc.sampler.addressW = TextureAddress::Clamp;
    }

    return Created::Success(RuntimeRenderTargetId{slot.Value(), storeId_});
}

Result<void> RuntimeRenderTargetStore::AddUser(RuntimeRenderTargetId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++record->users;
    return Result<void>::Success();
}

Result<void> RuntimeRenderTargetStore::Release(RuntimeRenderTargetId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return --record->users != 0 ? Result<void>::Success() : records_.TryRemove(id.slot);
}

Result<void> RuntimeRenderTargetStore::Reshape(RuntimeRenderTargetId id,
                                               const RenderTargetShape& shape) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    RenderTargetTextureDesc desc = record->desc;
    ApplyRenderTargetShape(shape, desc);
    if (CheckRenderTargetDesc(desc) != RenderTargetTextureIssue::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(RenderTargetShapeOf(record->desc) == shape)) {
        record->desc = desc;
        ++record->version;
    }

    return Result<void>::Success();
}

const RuntimeRenderTargetStore::Record*
RuntimeRenderTargetStore::Find(RuntimeRenderTargetId id) const noexcept {
    return id.store == storeId_ ? records_.Find(id.slot) : nullptr;
}

RuntimeRenderTargetStore::Record*
RuntimeRenderTargetStore::FindRecord(RuntimeRenderTargetId id) noexcept {
    return id.store == storeId_ ? records_.Find(id.slot) : nullptr;
}

} // namespace rocks
