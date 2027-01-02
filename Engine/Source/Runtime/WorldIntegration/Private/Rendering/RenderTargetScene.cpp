#include <WorldIntegration/Rendering/RenderTargetScene.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogRenderTargetScene{"WorldIntegration.RenderTargets"};

} // namespace

RenderTargetScene::RenderTargetScene(Allocator& allocator) noexcept
    : allocator_(allocator), store_(allocator), assets_(allocator), reads_(allocator),
      drawing_(allocator, *this) {
}

RenderTargetScene::~RenderTargetScene() noexcept {
    drawing_.Detach(false);
    Detach();
}

Result<void> RenderTargetScene::Attach(TextureRenderCache& textures) noexcept {
    Detach();
    if (auto attached = textures.AttachStore(store_); !attached) {
        return attached;
    }

    textures_ = &textures;
    for (AssetUse& use : assets_) {
        auto acquired = textures.Acquire(use.asset);
        use.held = static_cast<bool>(acquired);
        if (!acquired) {
            Log::Error(LogRenderTargetScene,
                       "Render target {Asset} could not be requested for the new render "
                       "connection: {Error}; writes to it fail",
                       use.asset, ErrorCodeName(acquired.Error()));
        }
    }

    return Result<void>::Success();
}

void RenderTargetScene::Detach() noexcept {
    if (textures_ == nullptr) {
        return;
    }

    for (const uint64 number : reads_) {
        textures_->CancelRenderTargetRead(number);
    }

    reads_.Clear();
    for (AssetUse& use : assets_) {
        if (use.held) {
            (void)textures_->Release(use.asset);
            use.held = false;
        }
    }

    textures_->DetachStore(store_);
    textures_ = nullptr;
}

Result<void> RenderTargetScene::CheckUsable(const RenderTargetRef& target) const noexcept {
    if (textures_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 캐시는 다른 World의 저장소도 안다. 여기서는 이 World의 것만 받는다.
    return !target.IsRuntime() || store_.Find(target.runtime) != nullptr
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotFound);
}

Result<RuntimeRenderTargetId>
RenderTargetScene::Create(const RenderTargetTextureDesc& desc) noexcept {
    return store_.Create(desc);
}

RenderTargetScene::AssetUse* RenderTargetScene::FindUse(AssetId asset) noexcept {
    for (AssetUse& use : assets_) {
        if (use.asset == asset) {
            return &use;
        }
    }

    return nullptr;
}

Result<void> RenderTargetScene::AddUser(const RenderTargetRef& target) noexcept {
    if (target.IsRuntime()) {
        return store_.AddUser(target.runtime);
    }

    if (target.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetUse* use = FindUse(target.asset);
    if (use != nullptr && (use->held || textures_ == nullptr)) {
        ++use->users;
        return Result<void>::Success();
    }

    if (use == nullptr) {
        if (auto reserved = assets_.TryEnsureCapacity(assets_.Size() + 1); !reserved) {
            return reserved;
        }
    }

    if (textures_ != nullptr) {
        if (auto acquired = textures_->Acquire(target.asset); !acquired) {
            return acquired;
        }
    }

    if (use == nullptr) {
        (void)assets_.TryPushBack(AssetUse{target.asset, 0, false});
        use = &assets_[assets_.Size() - 1];
    }

    ++use->users;
    use->held = textures_ != nullptr;
    return Result<void>::Success();
}

Result<void> RenderTargetScene::Release(const RenderTargetRef& target) noexcept {
    if (target.IsRuntime()) {
        return store_.Release(target.runtime);
    }

    AssetUse* use = FindUse(target.asset);
    if (use == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--use->users != 0) {
        return Result<void>::Success();
    }

    if (use->held) {
        (void)textures_->Release(target.asset);
    }

    return assets_.TryRemoveAtSwap(static_cast<usize>(use - assets_.Data()));
}

Result<void> RenderTargetScene::Reshape(const RenderTargetRef& target,
                                        const RenderTargetShape& shape) noexcept {
    if (textures_ == nullptr && target.IsRuntime()) {
        return store_.Reshape(target.runtime, shape);
    }

    if (auto usable = CheckUsable(target); !usable) {
        return usable;
    }

    return textures_->ReshapeRenderTarget(target, shape);
}

Result<RenderTargetShape>
RenderTargetScene::FindShape(const RenderTargetRef& target) const noexcept {
    using Shape = Result<RenderTargetShape>;
    if (target.IsRuntime()) {
        const RuntimeRenderTargetStore::Record* record = store_.Find(target.runtime);
        return record != nullptr ? Shape::Success(RenderTargetShapeOf(record->desc))
                                 : Shape::Failure(ErrorCode::NotFound);
    }

    return textures_ != nullptr ? textures_->FindRenderTargetShape(target)
                                : Shape::Failure(ErrorCode::Unsupported);
}

Result<uint64> RenderTargetScene::DrawMaterial(const RenderTargetRef& target,
                                               const SceneMaterialRef& material,
                                               RenderTargetDrawDone done) noexcept {
    return NoteInGroup(drawing_.Draw(target, material, Move(done)));
}

Result<uint64> RenderTargetScene::DrawPasses(const RenderTargetRef& target,
                                             UniquePtr<RenderTargetPassSource> passes,
                                             RenderTargetDrawDone done) noexcept {
    return NoteInGroup(drawing_.DrawPasses(target, Move(passes), Move(done)));
}

void RenderTargetScene::CancelDraw(uint64 number) noexcept {
    drawing_.Cancel(number);
}

Result<void> RenderTargetScene::Copy(const RenderTargetRef& destination,
                                     const RenderTargetRef& source) noexcept {
    return NoteInGroup(drawing_.Copy(destination, source));
}

Result<uint64> RenderTargetScene::BeginGroup() noexcept {
    return drawing_.BeginGroup();
}

Result<void> RenderTargetScene::EndGroup(RenderTargetDrawDone done) noexcept {
    return drawing_.EndGroup(Move(done));
}

void RenderTargetScene::CancelGroup(uint64 number) noexcept {
    drawing_.CancelGroup(number);
}

void RenderTargetScene::ProtectInGroup(const RenderTargetRef& target) noexcept {
    drawing_.Protect(target);
}

Result<RenderTargetWriteTarget>
RenderTargetScene::WriteTarget(const RenderTargetRef& target) noexcept {
    auto usable = CheckUsable(target);
    return usable ? textures_->WriteTarget(target)
                  : Result<RenderTargetWriteTarget>::Failure(usable.Error());
}

Result<void> RenderTargetScene::Upload(const RenderTargetRef& target, uint32 mipLevel,
                                       const graphics::TextureRegion2D& region,
                                       uint64 sourceRowPitch, Span<const uint8> pixels) noexcept {
    if (!drawing_.IsGroupOpen()) {
        if (auto usable = CheckUsable(target); !usable) {
            return usable;
        }

        // lane 작업은 packet보다 앞선다. 먼저 부른 그리기가 새 내용을 보게 된다.
        return drawing_.IsBusy() ? Result<void>::Failure(ErrorCode::Busy)
                                 : textures_->UploadRenderTarget(target, mipLevel, region,
                                                                 sourceRowPitch, pixels);
    }

    auto blob = render::RenderBlob::TryCopy(allocator_, pixels);
    return blob ? Upload(target, mipLevel, region, sourceRowPitch, Move(blob.Value()))
                : NoteInGroup(Result<void>::Failure(blob.Error()));
}

Result<void> RenderTargetScene::Upload(const RenderTargetRef& target, uint32 mipLevel,
                                       const graphics::TextureRegion2D& region,
                                       uint64 sourceRowPitch,
                                       render::RenderBlob&& pixels) noexcept {
    if (auto usable = CheckUsable(target); !usable) {
        return NoteInGroup(Move(usable));
    }

    if (drawing_.IsGroupOpen()) {
        return NoteInGroup(
            drawing_.QueueUpload(target, mipLevel, region, sourceRowPitch, Move(pixels)));
    }

    return drawing_.IsBusy() ? Result<void>::Failure(ErrorCode::Busy)
                             : UploadNow(target, mipLevel, region, sourceRowPitch, Move(pixels));
}

Result<void> RenderTargetScene::UploadNow(const RenderTargetRef& target, uint32 mipLevel,
                                          const graphics::TextureRegion2D& region,
                                          uint64 sourceRowPitch,
                                          render::RenderBlob&& pixels) noexcept {
    return textures_ != nullptr ? textures_->UploadRenderTarget(target, mipLevel, region,
                                                                sourceRowPitch, Move(pixels))
                                : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RenderTargetScene::Clear(const RenderTargetRef& target,
                                      const LinearColor& color) noexcept {
    if (auto usable = CheckUsable(target); !usable) {
        return NoteInGroup(Move(usable));
    }

    if (!drawing_.IsBusy() && !drawing_.IsGroupOpen()) {
        auto cleared = textures_->ClearRenderTarget(target, color);
        if (cleared || cleared.Error() != ErrorCode::NotReady) {
            return cleared;
        }
    }

    // 앞선 요청이 있거나 대상을 아직 읽는 중이면 줄에 선다.
    return NoteInGroup(drawing_.Clear(target, color));
}

Result<void> RenderTargetScene::FinishWrite(const RenderTargetRef& target,
                                            RenderTargetMips mips) noexcept {
    if (auto usable = CheckUsable(target); !usable) {
        return usable;
    }

    return textures_->FinishRenderTargetWrite(target, mips);
}

Result<uint64> RenderTargetScene::Read(const RenderTargetRef& target, uint32 layer,
                                       uint32 mipLevel) noexcept {
    using Begun = Result<uint64>;
    if (auto usable = CheckUsable(target); !usable) {
        return NoteInGroup(Begun::Failure(usable.Error()));
    }

    if (auto reserved = reads_.TryEnsureCapacity(reads_.Size() + 1); !reserved) {
        return NoteInGroup(Begun::Failure(reserved.Error()));
    }

    const bool isInGroup = drawing_.IsGroupOpen();
    auto number = isInGroup ? textures_->HoldRenderTargetRead(target, layer, mipLevel)
                            : textures_->ReadRenderTarget(target, layer, mipLevel);
    if (!number) {
        return NoteInGroup(Move(number));
    }

    (void)reads_.TryPushBack(number.Value());
    if (!isInGroup) {
        return number;
    }

    if (auto queued = drawing_.QueueRead(target, number.Value()); !queued) {
        CancelRead(number.Value());
        return NoteInGroup(Begun::Failure(queued.Error()));
    }

    return number;
}

Result<void> RenderTargetScene::PostHeldRead(uint64 number) noexcept {
    return textures_ != nullptr ? textures_->PostHeldRenderTargetRead(number)
                                : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RenderTargetScene::CheckRead(uint64 number) const noexcept {
    return textures_ != nullptr ? textures_->CheckRenderTargetRead(number)
                                : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<RenderTargetRead> RenderTargetScene::TakeRead(uint64 number) noexcept {
    using Taken = Result<RenderTargetRead>;
    if (textures_ == nullptr) {
        return Taken::Failure(ErrorCode::Unsupported);
    }

    bool known = false;
    for (const uint64 read : reads_) {
        known = known || read == number;
    }

    if (!known) {
        return Taken::Failure(ErrorCode::NotFound);
    }

    auto taken = textures_->TakeRenderTargetRead(number);
    if (taken || taken.Error() != ErrorCode::NotReady) {
        (void)DropRead(number);
    }

    return taken;
}

void RenderTargetScene::CancelRead(uint64 number) noexcept {
    if (textures_ != nullptr && DropRead(number)) {
        textures_->CancelRenderTargetRead(number);
    }
}

bool RenderTargetScene::DropRead(uint64 number) noexcept {
    for (usize index = 0; index < reads_.Size(); ++index) {
        if (reads_[index] == number) {
            (void)reads_.TryRemoveAtSwap(index);
            return true;
        }
    }

    return false;
}

} // namespace rocks
