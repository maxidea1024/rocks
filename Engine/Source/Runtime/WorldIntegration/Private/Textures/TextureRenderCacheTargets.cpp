#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderTargetResource.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// TextureRenderCache의 render target이다(Docs/Design/RenderTargetTexture 5장). 판 규칙의
// 번호는 5.2절의 번호다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderTargetCache{"WorldIntegration.RenderTargets"};

// 두 샘플러 설정이 다른 장치 샘플러가 되면 to의 장치 샘플러를 out에 쓰고 참을 준다.
bool IsSamplerChanged(const TextureSamplerSettings& from, const TextureSamplerSettings& to,
                      graphics::SamplerDesc& out) noexcept {
    graphics::SamplerDesc before;
    return MakePlatformSampler(from, before) && MakePlatformSampler(to, out) && !(before == out);
}

} // namespace

Result<void> TextureRenderCache::ReadRenderTargetAsset(const AssetLease& lease,
                                                       RenderTargetAsset& out) const noexcept {
    Result<void> result = Result<void>::Success();
    auto opened = manager_.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto type = registry.AcquireType(access, object);
        if (!type) {
            result = Result<void>::Failure(type.Error());
            return;
        }

        TextureDimension dimension = TextureDimension::Texture2D;
        if (!RenderTargetDimensionOf(type.Value(), dimension)) {
            return;
        }

        auto resolved = registry.Resolve<RenderTargetTexture>(access, object);
        if (!resolved) {
            result = Result<void>::Failure(resolved.Error());
            return;
        }

        auto borrowed = resolved.Value().Get();
        if (!borrowed) {
            result = Result<void>::Failure(borrowed.Error());
            return;
        }

        const RenderTargetTexture& asset = *borrowed.Value();
        out.isRenderTarget = true;
        out.desc = ReadRenderTargetDesc(asset, dimension);
        out.group = asset.lodGroup;
    });
    if (!opened) {
        return opened;
    }

    return result;
}

void TextureRenderCache::AdoptRenderTarget(const RenderTargetRef& texture, Entry& entry,
                                           Version& version,
                                           const RenderTargetAsset& asset) noexcept {
    version.info.isRenderTarget = true;
    version.target = asset.desc;
    ErrorCode error = ErrorCode::None;
    if (!entry.target) {
        auto made = UniquePtr<RenderTargetState>::TryMake(allocator_);
        if (!made) {
            // 상태가 없으면 render target 항목이 아니다. 보통 텍스처처럼 다음 바꾸기 뒤에 다시
            // 읽는다.
            Fail(texture, entry, version, made.Error(), render::CookedTextureIssue::None,
                 "created as a render target");
            return;
        }

        entry.target = Move(made.Value());
        RenderTargetState& state = *entry.target;
        state.lease = Move(version.lease);
        state.group = asset.group;
        state.asset = asset.desc;
        state.desired = asset.desc;
        if (&version == &entry.current && entry.next) {
            // 첫 판을 읽는 동안 다시 저장했다. 이제부터 새 판은 reload로 읽는다.
            state.reload = Move(entry.next);
            entry.next.Reset();
        }
    }

    // 상태가 이미 있으면 이 판은 새 판보다 늦게 온 첫 판이다. 자기 값으로 만들고, 새 판이 곧
    // 바꾼다. 어느 쪽이든 판은 lease를 갖지 않는다.
    version.lease = AssetLease{};
    version.ticket = LoadTicket{};
    if (auto created = CreateRenderTarget(texture, *entry.target, version, asset.desc); !created) {
        error = created.Error();
        version.info.state = TextureRenderState::Failed;
        version.info.error = error;
        LogRenderTargetFailure(texture, asset.desc, error);
    }
}

Result<void> TextureRenderCache::CreateRenderTarget(const RenderTargetRef& texture,
                                                    RenderTargetState& state, Version& version,
                                                    const RenderTargetTextureDesc& desc) noexcept {
    auto deviceDesc = MakeRenderTargetDeviceDesc(desc, device_);
    if (!deviceDesc) {
        return Result<void>::Failure(deviceDesc.Error());
    }

    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    version.info.handle = handle.Value();
    if (auto mapped = handles_.Insert(HandleKey(handle.Value()), texture); !mapped) {
        RetireHandle(texture, version);
        return Result<void>::Failure(mapped.Error());
    }

    render::RenderTargetCreation creation;
    creation.handle = handle.Value();
    creation.desc = deviceDesc.Value();
    creation.clearColor = graphics::ClearColor{desc.clearColor.r, desc.clearColor.g,
                                               desc.clearColor.b, desc.clearColor.a};
    if (auto posted = lane_.PostResource(Move(creation), &render::CreateRenderTargetOnLane);
        !posted) {
        RetireHandle(texture, version);
        return posted;
    }

    if (!state.filterWarned && !CanFilterRenderTarget(desc, device_)) {
        state.filterWarned = true;
        Log::Warning(LogRenderTargetCache,
                     "Render target {Asset} is read with point sampling: this device cannot filter "
                     "{Format}",
                     texture, graphics::PixelFormatName(deviceDesc.Value().format));
    }

    version.serial = nextSerial_++;
    version.target = desc;
    TextureRenderInfo& info = version.info;
    info.isRenderTarget = true;
    info.supportsStorage = desc.supportsStorage;
    info.state = TextureRenderState::Uploading;
    info.error = ErrorCode::None;
    info.dimension = deviceDesc.Value().dimension;
    info.format = deviceDesc.Value().format;
    info.group = state.group;
    info.width = desc.sizeX;
    info.height = desc.sizeY;
    info.depth = desc.sizeZ;
    info.slices = graphics::TextureSliceCount(deviceDesc.Value());
    info.mips = deviceDesc.Value().mipLevels;
    return Result<void>::Success();
}

void TextureRenderCache::ApplyReload(const RenderTargetRef& texture, Entry& entry) noexcept {
    if (!entry.target || !entry.target->reload) {
        return;
    }

    RenderTargetState& state = *entry.target;
    if (state.reload->info.state == TextureRenderState::Failed) {
        state.reload.Reset();
        entry.nextFailed = true;
        return;
    }

    if (!state.reload->lease.IsValid()) {
        return;
    }

    RenderTargetAsset asset;
    if (auto read = ReadRenderTargetAsset(state.reload->lease, asset); !read) {
        Fail(texture, entry, *state.reload, read.Error(), render::CookedTextureIssue::None, "read");
        state.reload.Reset();
        entry.nextFailed = true;
        return;
    }

    if (!asset.isRenderTarget) {
        // 보통 텍스처가 됐다. 만들던 render target을 버리고 보통의 새 판으로 올린다.
        UniquePtr<Version> version = Move(state.reload);
        DropNext(texture, entry);
        entry.target.Reset();
        entry.next = Move(version);
        return;
    }

    // 규칙 5: 에셋의 모양이 바뀌면 실행 중 모양을 버린다.
    if (state.asset.dimension != asset.desc.dimension ||
        !(RenderTargetShapeOf(state.asset) == RenderTargetShapeOf(asset.desc))) {
        state.hasShape = false;
    }

    // 규칙 1: 가장 새 에셋 필드 위에 실행 중 모양을 얹는다.
    const RenderTargetShape shape = RenderTargetShapeOf(state.desired);
    state.lease = Move(state.reload->lease);
    state.reload.Reset();
    state.group = asset.group;
    state.asset = asset.desc;
    state.desired = asset.desc;
    state.assetPending = true;
    state.assetMissing = true;
    if (state.hasShape) {
        ApplyRenderTargetShape(shape, state.desired);
    }
}

Result<void> TextureRenderCache::ReconcileRenderTarget(const RenderTargetRef& texture,
                                                       Entry& entry) noexcept {
    RenderTargetState& state = *entry.target;
    if (Version* newest = NewestRenderTarget(entry);
        newest != nullptr && SameRenderTargetStorage(newest->target, state.desired)) {
        // 규칙 2: 텍스처와 내용을 그대로 두고 나머지만 고친다.
        state.assetPending = false;
        state.failure = ErrorCode::None;
        newest->info.group = state.group;
        const bool isCreated = newest->info.state != TextureRenderState::Failed;
        if (isCreated && state.assetMissing) {
            // 만드는 중인 판이면 이제 에셋의 새 판이기도 하다(실패하면 에셋이 다시 빠진다).
            newest->fromAsset = true;
            state.assetMissing = false;
        }

        const TextureSamplerSettings previous = newest->target.sampler;
        ErrorCode samplerFailure = ErrorCode::None;
        graphics::SamplerDesc sampler;
        if (isCreated && IsSamplerChanged(newest->target.sampler, state.desired.sampler, sampler)) {
            render::TextureSamplerChange change;
            change.handle = newest->info.handle;
            change.sampler = sampler;
            if (auto posted = lane_.PostResource(Move(change), &render::SetTextureSamplerOnLane);
                !posted) {
                samplerFailure = posted.Error();
                if (samplerFailure != state.samplerFailure) {
                    Log::Error(LogRenderTargetCache,
                               "The sampler of render target {Asset} could not be changed: "
                               "{Error}; it is tried again",
                               texture, ErrorCodeName(samplerFailure));
                }
            }
        }

        newest->target = state.desired;
        if (samplerFailure != ErrorCode::None) {
            // 장치는 아직 옛 샘플러다. 다음 Update가 다시 바꾼다.
            newest->target.sampler = previous;
        }

        state.samplerFailure = samplerFailure;
        return isCreated ? Result<void>::Success() : Result<void>::Failure(newest->info.error);
    }

    if (entry.next) {
        // 규칙 3: 지금 만드는 판이 나온 뒤에 마지막 값으로 하나를 더 만든다.
        return Result<void>::Success();
    }

    if (state.failure != ErrorCode::None && SameRenderTargetStorage(state.failed, state.desired)) {
        // 규칙 6: 같은 값을 다시 만들지 않는다.
        state.assetPending = false;
        return Result<void>::Failure(state.failure);
    }

    auto made = UniquePtr<Version>::TryMake(allocator_);
    Result<void> created = made ? CreateRenderTarget(texture, state, *made.Value(), state.desired)
                                : Result<void>::Failure(made.Error());
    if (!created) {
        state.assetPending = false;
        state.failed = state.desired;
        state.failure = created.Error();
        LogRenderTargetFailure(texture, state.desired, created.Error());
        return created;
    }

    state.failure = ErrorCode::None;
    entry.next = Move(made.Value());
    entry.next->fromAsset = state.assetMissing;
    state.assetPending = false;
    state.assetMissing = false;
    return Result<void>::Success();
}

void TextureRenderCache::NoteRenderTargetFailure(Entry& entry) noexcept {
    entry.target->failed = entry.next->target;
    entry.target->failure = entry.next->info.error;
    entry.target->assetMissing |= entry.next->fromAsset;
}

TextureRenderCache::Version* TextureRenderCache::NewestRenderTarget(Entry& entry) noexcept {
    if (entry.next) {
        return entry.next.Get();
    }

    return entry.current.info.isRenderTarget ? &entry.current : nullptr;
}

Result<void> TextureRenderCache::CheckRenderTargetEntry(const Entry* entry) noexcept {
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->target) {
        return Result<void>::Success();
    }

    const TextureRenderInfo& info = entry->current.info;
    if (info.state == TextureRenderState::Loading ||
        (info.state == TextureRenderState::Failed && entry->next)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Failure(
        info.state == TextureRenderState::Failed ? info.error : ErrorCode::TypeMismatch);
}

void TextureRenderCache::LogRenderTargetFailure(const RenderTargetRef& texture,
                                                const RenderTargetTextureDesc& desc,
                                                ErrorCode error) noexcept {
    Log::Error(LogRenderTargetCache,
               "Render target {Asset} could not be created as {Width}x{Height}x{Depth} "
               "({Slices} slices, {Format}): {Error}",
               texture, desc.sizeX, desc.sizeY, desc.sizeZ, desc.slices,
               graphics::PixelFormatName(RenderTargetPixelFormat(desc.format)),
               ErrorCodeName(error));
}

Result<void> TextureRenderCache::ReshapeRenderTarget(const RenderTargetRef& texture,
                                                     const RenderTargetShape& shape) noexcept {
    if (texture.IsRuntime()) {
        if (shutDown_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        RuntimeRenderTargetStore* store = StoreOf(texture.runtime.store);
        if (store == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto reshaped = store->Reshape(texture.runtime, shape); !reshaped) {
            return reshaped;
        }

        if (entries_.Find(texture) == nullptr) {
            // 처음 쓰거나 읽을 때 만든다. 장치가 못 하는 모양인지만 본다.
            auto desc = MakeRenderTargetDeviceDesc(store->Find(texture.runtime)->desc, device_);
            return desc ? Result<void>::Success() : Result<void>::Failure(desc.Error());
        }

        auto opened = OpenRuntime(texture.runtime);
        return opened ? ReconcileRenderTarget(texture, *opened.Value())
                      : Result<void>::Failure(opened.Error());
    }

    Entry* entry = entries_.Find(texture);
    if (auto checked = CheckRenderTargetEntry(entry); !checked) {
        return checked;
    }

    RenderTargetState& state = *entry->target;
    RenderTargetTextureDesc desired = state.asset;
    ApplyRenderTargetShape(shape, desired);
    if (CheckRenderTargetDesc(desired) != RenderTargetTextureIssue::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state.hasShape = true;
    state.desired = desired;
    return ReconcileRenderTarget(texture, *entry);
}

Result<TextureRenderCache::Entry*>
TextureRenderCache::OpenTarget(const RenderTargetRef& texture) noexcept {
    if (texture.IsRuntime()) {
        return OpenRuntime(texture.runtime);
    }

    Entry* entry = entries_.Find(texture);
    auto checked = CheckRenderTargetEntry(entry);
    return checked ? Result<Entry*>::Success(entry) : Result<Entry*>::Failure(checked.Error());
}

Result<RenderTargetShape>
TextureRenderCache::FindRenderTargetShape(const RenderTargetRef& texture) const noexcept {
    if (texture.IsRuntime()) {
        if (shutDown_) {
            return Result<RenderTargetShape>::Failure(ErrorCode::ShuttingDown);
        }

        const RuntimeRenderTargetStore::Record* record = RecordOf(texture.runtime);
        return record != nullptr
                   ? Result<RenderTargetShape>::Success(RenderTargetShapeOf(record->desc))
                   : Result<RenderTargetShape>::Failure(ErrorCode::NotFound);
    }

    const Entry* entry = entries_.Find(texture);
    if (auto checked = CheckRenderTargetEntry(entry); !checked) {
        return Result<RenderTargetShape>::Failure(checked.Error());
    }

    return Result<RenderTargetShape>::Success(RenderTargetShapeOf(entry->target->desired));
}

Result<TextureRenderCache::Version*>
TextureRenderCache::WritableVersion(const RenderTargetRef& texture) noexcept {
    using Target = Result<Version*>;
    auto opened = OpenTarget(texture);
    if (!opened) {
        return Target::Failure(opened.Error());
    }

    Entry* const entry = opened.Value();
    // 만들지 못한 새 판은 다음 Update가 버린다. 그때까지 지금 판에 쓴다.
    Version* version = NewestRenderTarget(*entry);
    if (version == entry->next.Get() && version != nullptr &&
        version->info.state == TextureRenderState::Failed) {
        version = entry->current.info.isRenderTarget ? &entry->current : nullptr;
    }

    if (version == nullptr) {
        // 보통 텍스처가 render target이 되는 중인데 만들지 못했다.
        return Target::Failure(entry->target->failure != ErrorCode::None ? entry->target->failure
                                                                         : ErrorCode::NotReady);
    }

    if (version->info.state == TextureRenderState::Failed) {
        return Target::Failure(version->info.error);
    }

    version->handedOut = true;
    return Target::Success(version);
}

Result<RenderTargetWriteTarget>
TextureRenderCache::WriteTarget(const RenderTargetRef& texture) noexcept {
    auto version = WritableVersion(texture);
    if (!version) {
        return Result<RenderTargetWriteTarget>::Failure(version.Error());
    }

    auto desc = MakeRenderTargetDeviceDesc(version.Value()->target, device_);
    if (!desc) {
        return Result<RenderTargetWriteTarget>::Failure(desc.Error());
    }

    const TextureRenderInfo& info = version.Value()->info;
    RenderTargetWriteTarget target;
    target.handle = info.handle;
    target.dimension = info.dimension;
    target.format = info.format;
    target.width = info.width;
    target.height = info.height;
    target.depth = info.depth;
    target.slices = info.slices;
    target.mips = info.mips;
    target.isInteger = IsIntegerRenderTargetFormat(version.Value()->target.format);
    target.supportsBlend = graphics::HasPixelFormatCaps(
        device_.GetPixelFormatCaps(desc.Value().format), graphics::PixelFormatCaps::Blendable);
    target.supportsStorage = info.supportsStorage;
    target.version = version.Value()->serial;
    target.isWritten = version.Value()->written;
    if (const Entry* entry = entries_.Find(texture)) {
        target.contentRevision = entry->contentRevision;
    }

    // 만든 render target에는 늘 그릴 수 있으므로 mip을 만드는 경로도 늘 있다.
    target.autoGenerateMips = version.Value()->target.autoGenerateMips && info.mips > 1;
    target.mipsFilter = RenderTargetMipFilter(version.Value()->target.mipsFilter);
    target.desc = desc.Value();
    return Result<RenderTargetWriteTarget>::Success(target);
}

Result<void> TextureRenderCache::UploadRenderTarget(const RenderTargetRef& texture, uint32 mipLevel,
                                                    const graphics::TextureRegion2D& region,
                                                    uint64 sourceRowPitch,
                                                    Span<const uint8> pixels) noexcept {
    auto blob = render::RenderBlob::TryCopy(allocator_, pixels);
    if (!blob) {
        return Result<void>::Failure(blob.Error());
    }

    return UploadRenderTarget(texture, mipLevel, region, sourceRowPitch, Move(blob.Value()));
}

Result<void> TextureRenderCache::UploadRenderTarget(const RenderTargetRef& texture, uint32 mipLevel,
                                                    const graphics::TextureRegion2D& region,
                                                    uint64 sourceRowPitch,
                                                    render::RenderBlob&& pixels) noexcept {
    auto version = WritableVersion(texture);
    if (!version) {
        return Result<void>::Failure(version.Error());
    }

    auto desc = MakeRenderTargetDeviceDesc(version.Value()->target, device_);
    if (!desc) {
        return Result<void>::Failure(desc.Error());
    }

    // lane에서 거절되면 부른 쪽이 알 수 없으므로 여기서 본다.
    auto layout =
        graphics::CheckTextureRegion(desc.Value(), mipLevel, region, sourceRowPitch, pixels.Size());
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    return lane_.UpdateTextureRegion(version.Value()->info.handle, mipLevel, region, sourceRowPitch,
                                     Move(pixels));
}

Result<void> TextureRenderCache::ClearRenderTarget(const RenderTargetRef& texture,
                                                   const LinearColor& color) noexcept {
    auto version = WritableVersion(texture);
    if (!version) {
        return Result<void>::Failure(version.Error());
    }

    render::RenderTargetClear clear;
    clear.handle = version.Value()->info.handle;
    clear.color = graphics::ClearColor{color.r, color.g, color.b, color.a};
    return lane_.PostResource(Move(clear), &render::ClearRenderTargetOnLane);
}

Result<void> TextureRenderCache::FinishRenderTargetWrite(const RenderTargetRef& texture,
                                                         RenderTargetMips mips) noexcept {
    auto opened = OpenTarget(texture);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    opened.Value()->contentRevision = ++contentEpoch_;
    auto target = WriteTarget(texture);
    if (!target) {
        // 만들지 못한 render target이다. 쓴 것이 없다.
        return Result<void>::Success();
    }

    WritableVersion(texture).Value()->written = true;
    if (mips == RenderTargetMips::UpToDate || !target.Value().autoGenerateMips) {
        return Result<void>::Success();
    }

    render::RenderTargetMipGeneration generation;
    generation.handle = target.Value().handle;
    generation.desc = target.Value().desc;
    generation.filter = target.Value().mipsFilter;
    return lane_.PostResource(Move(generation), &render::GenerateRenderTargetMipsOnLane);
}

Result<uint64> TextureRenderCache::ReadRenderTarget(const RenderTargetRef& texture, uint32 layer,
                                                    uint32 mipLevel) noexcept {
    if (shutDown_) {
        return Result<uint64>::Failure(ErrorCode::ShuttingDown);
    }

    auto version = WritableVersion(texture);
    if (!version) {
        return Result<uint64>::Failure(version.Error());
    }

    auto desc = MakeRenderTargetDeviceDesc(version.Value()->target, device_);
    if (!desc) {
        return Result<uint64>::Failure(desc.Error());
    }

    return reads_.Request(version.Value()->info.handle, desc.Value(), mipLevel, layer);
}

Result<uint64> TextureRenderCache::HoldRenderTargetRead(const RenderTargetRef& texture,
                                                        uint32 layer, uint32 mipLevel) noexcept {
    if (shutDown_) {
        return Result<uint64>::Failure(ErrorCode::ShuttingDown);
    }

    auto version = WritableVersion(texture);
    if (!version) {
        return Result<uint64>::Failure(version.Error());
    }

    auto desc = MakeRenderTargetDeviceDesc(version.Value()->target, device_);
    if (!desc) {
        return Result<uint64>::Failure(desc.Error());
    }

    return reads_.RequestHeld(version.Value()->info.handle, desc.Value(), mipLevel, layer);
}

Result<void> TextureRenderCache::PostHeldRenderTargetRead(uint64 number) noexcept {
    return reads_.PostHeld(number);
}

Result<void> TextureRenderCache::CheckRenderTargetRead(uint64 number) const noexcept {
    return reads_.Check(number);
}

Result<RenderTargetRead> TextureRenderCache::TakeRenderTargetRead(uint64 number) noexcept {
    return reads_.Take(number);
}

void TextureRenderCache::CancelRenderTargetRead(uint64 number) noexcept {
    reads_.Cancel(number);
}

void TextureRenderCache::PostRenderTargetReads() noexcept {
    reads_.PostAll();
}

} // namespace rocks
