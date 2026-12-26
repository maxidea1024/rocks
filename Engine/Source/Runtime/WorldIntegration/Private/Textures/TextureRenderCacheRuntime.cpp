#include <Core/Move.h>
#include <RenderBase/RenderTargetResource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// TextureRenderCache의 실행 중 render target이다(Docs/Design/RenderTargetTexture.ko.md 6장). 값은
// 붙인 저장소가 갖고, 여기는 GPU 텍스처의 항목만 만들고 놓는다. 판 규칙은 에셋과 같다
// (TextureRenderCacheTargets.cpp).
namespace rocks {

Result<void> TextureRenderCache::AttachStore(RuntimeRenderTargetStore& store) noexcept {
    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (StoreOf(store.StoreId()) != nullptr) {
        return Result<void>::Success();
    }

    if (auto reserved = stores_.TryEnsureCapacity(stores_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto restarted = RestartStore(store.StoreId()); !restarted) {
        return restarted;
    }

    // 용량을 확보했으므로 실패하지 않는다.
    (void)stores_.TryPushBack(&store);
    return Result<void>::Success();
}

Result<void> TextureRenderCache::RestartStore(uint32 store) noexcept {
    Result<void> result = Result<void>::Success();
    entries_.ForEach([&](const RenderTargetRef& texture, Entry& entry) noexcept {
        if (texture.IsRuntime() && texture.runtime.store == store && result) {
            result = RestartVersion(entry.current);
            if (result && entry.next) {
                result = RestartVersion(*entry.next);
            }

            entry.contentRevision = ++contentEpoch_;
        }
    });
    return result;
}

Result<void> TextureRenderCache::RestartVersion(Version& version) noexcept {
    if (version.info.state == TextureRenderState::Failed) {
        return Result<void>::Success();
    }

    const LinearColor& color = version.target.clearColor;
    render::RenderTargetClear clear;
    clear.handle = version.info.handle;
    clear.color = graphics::ClearColor{color.r, color.g, color.b, color.a};
    if (auto posted = lane_.PostResource(Move(clear), &render::ClearRenderTargetOnLane); !posted) {
        return posted;
    }

    version.serial = nextSerial_++;
    version.written = false;
    return Result<void>::Success();
}

void TextureRenderCache::DetachStore(const RuntimeRenderTargetStore& store) noexcept {
    for (usize index = 0; index < stores_.Size(); ++index) {
        if (stores_[index] == &store) {
            // 남은 항목은 저장소에서 지워진 것과 같다.
            (void)stores_.TryRemoveAtSwap(index);
            return;
        }
    }
}

RuntimeRenderTargetStore* TextureRenderCache::StoreOf(uint32 store) const noexcept {
    for (RuntimeRenderTargetStore* attached : stores_) {
        if (attached->StoreId() == store) {
            return attached;
        }
    }

    return nullptr;
}

const RuntimeRenderTargetStore::Record*
TextureRenderCache::RecordOf(RuntimeRenderTargetId id) const noexcept {
    const RuntimeRenderTargetStore* store = StoreOf(id.store);
    return store != nullptr ? store->Find(id) : nullptr;
}

Result<TextureRenderCache::Entry*>
TextureRenderCache::OpenRuntime(RuntimeRenderTargetId id) noexcept {
    using Opened = Result<Entry*>;
    if (shutDown_) {
        return Opened::Failure(ErrorCode::ShuttingDown);
    }

    const RuntimeRenderTargetStore::Record* record = RecordOf(id);
    if (record == nullptr) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    const RenderTargetRef target(id);
    if (Entry* existing = entries_.Find(target)) {
        if (existing->seenVersion != record->version) {
            SyncRuntime(id, *existing);
            // 실패는 안에서 적고 알린다.
            (void)ReconcileRenderTarget(target, *existing);
        }

        return Opened::Success(existing);
    }

    auto state = UniquePtr<RenderTargetState>::TryMake(allocator_);
    if (!state) {
        return Opened::Failure(state.Error());
    }

    state.Value()->asset = record->desc;
    state.Value()->desired = record->desc;
    Entry entry;
    entry.seenVersion = record->version;
    entry.target = Move(state.Value());
    if (auto inserted = entries_.Insert(target, Move(entry)); !inserted) {
        return Opened::Failure(inserted.Error());
    }

    Entry& made = *entries_.Find(target);
    made.current.info.isRenderTarget = true;
    made.current.target = record->desc;
    made.current.fromAsset = false;
    if (auto created = CreateRenderTarget(target, *made.target, made.current, record->desc);
        !created) {
        made.current.info.state = TextureRenderState::Failed;
        made.current.info.error = created.Error();
        LogRenderTargetFailure(target, record->desc, created.Error());
    }

    return Opened::Success(&made);
}

void TextureRenderCache::SyncRuntime(RuntimeRenderTargetId id, Entry& entry) noexcept {
    const RuntimeRenderTargetStore::Record* record = RecordOf(id);
    if (record == nullptr || record->version == entry.seenVersion) {
        return;
    }

    entry.seenVersion = record->version;
    entry.target->asset = record->desc;
    entry.target->desired = record->desc;
}

bool TextureRenderCache::DropOneReleased() noexcept {
    RenderTargetRef released;
    entries_.ForEach([&](const RenderTargetRef& texture, const Entry& entry) noexcept {
        if (released.IsNull() && texture.IsRuntime() && entry.users == 0 &&
            RecordOf(texture.runtime) == nullptr) {
            released = texture;
        }
    });
    if (released.IsNull()) {
        return false;
    }

    // 지난 프레임에 쓴 packet이 아직 있을 수 있으므로 나간 판은 놓기 대기 줄에 넣는다.
    Entry& entry = *entries_.Find(released);
    DropNext(released, entry);
    Discard(released, entry.current);
    (void)entries_.Erase(released);
    return true;
}

} // namespace rocks
