#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/FindAssetManager.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ComponentAssetLoader)

// 컴포넌트 에셋 로드다(Docs/Design/EngineRuntime 33장).
namespace rocks {

namespace {

constexpr LogCategory LogComponentAssetLoader{"EngineAssets.ComponentAssetLoader"};

} // namespace

ComponentAssetLoader::ComponentAssetLoader(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), shared_(allocator), objectShared_(allocator) {
}

ComponentAssetLoader::~ComponentAssetLoader() {
    // Initialize가 실패했거나 Deinitialize 없이 파괴되는 경우도 통지 창을 닫고 항목을 놓는다.
    if (!closed_) {
        closed_ = true;
        if (inbox_) {
            inbox_->owner = nullptr;
        }

        entries_.Clear();
        shared_.Clear();
        objectShared_.Clear();
    }
}

WorldSubsystemType ComponentAssetLoader::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ComponentAssetLoader>();
    type.name = "ComponentAssetLoader";
    type.shouldCreate = &WorldSubsystemWithPreview;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ComponentAssetLoader>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> ComponentAssetLoader::Initialize(World& world) noexcept {
    auto inbox = SharedPtr<Inbox>::TryMake(allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->owner = this;
    world_ = &world;
    manager_ = FindAssetManager(world);
    return Result<void>::Success();
}

void ComponentAssetLoader::Deinitialize(World& world) noexcept {
    (void)world;
    closed_ = true;
    if (inbox_) {
        inbox_->owner = nullptr;
    }

    // 티켓을 놓으면 AssetManager가 다음 Pump에 Cancelled를 보내지만 inbox가 닫혀 무동작이다.
    entries_.Clear();
    shared_.Clear();
    objectShared_.Clear();
    stats_.pending = 0;
    stats_.held = 0;
    stats_.refreshing = 0;
    stats_.sharedValues = 0;
}

Result<void> ComponentAssetLoader::BindManager(AssetManager& manager) noexcept {
    if (manager_ == &manager) {
        return Result<void>::Success();
    }

    // 항목은 묶인 manager가 있어야 생기므로 묶이지 않은 loader에는 항목이 없다.
    if (manager_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    manager_ = &manager;
    return Result<void>::Success();
}

Result<void> ComponentAssetLoader::Request(ObjectHandle component, uint32 slot, AssetId asset,
                                           TypeId expectedType,
                                           ComponentAssetReadyFn ready) noexcept {
    if (component.IsNull() || asset.IsNull() || ready == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (closed_ || !inbox_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // 교체: 옛 항목을 먼저 놓는다(옛 티켓의 늦은 callback은 serial이 달라 버린다 — 33.3절 3).
    Release(component, slot);
    if (manager_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const Key key{component, slot};
    Entry entry;
    entry.serial = nextSerial_++;
    entry.asset = asset;
    entry.ready = ready;
    entry.expectedType = expectedType;
    entry.watch.Note(*manager_, asset);
    const uint64 serial = entry.serial;
    if (auto inserted = entries_.Insert(key, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 요청이 실패하면 callback은 등록되지 않으므로 항목을 지워도 늦은 통지가 없다.
    auto ticket = RequestTicket(key, serial, asset, expectedType);
    if (!ticket) {
        (void)entries_.Erase(key);
        return Result<void>::Failure(ticket.Error());
    }

    entries_.Find(key)->ticket = Move(ticket.Value());
    ++stats_.requests;
    ++stats_.pending;
    return Result<void>::Success();
}

Result<LoadTicket> ComponentAssetLoader::RequestTicket(Key key, uint64 serial, AssetId asset,
                                                       TypeId expectedType) noexcept {
    AssetRequest request;
    request.id = asset;
    request.expectedType = expectedType;
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return ticket;
    }

    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [inbox = inbox_, key, serial](Result<AssetLease> lease,
                                                  const AssetDiagnostic& diagnostic) noexcept {
            // loader가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다(33.3절 5).
            if (inbox->owner != nullptr) {
                inbox->owner->OnReady(key, serial, Move(lease), diagnostic.reported);
            }
        });
    if (!callback) {
        return Result<LoadTicket>::Failure(callback.Error());
    }

    if (auto registered = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !registered) {
        return Result<LoadTicket>::Failure(registered.Error());
    }

    return ticket;
}

void ComponentAssetLoader::RequestChangedAssets() noexcept {
    if (closed_ || manager_ == nullptr) {
        return;
    }

    // 한 번도 바꾸지 않은 AssetManager(게임)면 로드가 끝날 때마다 훑지 않는다.
    const uint64 completed = manager_->CompletedRefreshes();
    if (completed == 0 || (completed == seenRefreshes_ && !recheck_)) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    entries_.ForEach([this](const Key& key, Entry& entry) noexcept {
        // 첫 통지 전이면 통지를 받은 다음에 본다(OnReady가 recheck_를 세운다).
        if (entry.state == EntryState::Pending) {
            return;
        }

        const bool failed =
            entry.nextSerial == 0 && (entry.nextFailed || entry.state == EntryState::Failed);
        if (entry.watch.NeedsRequest(*manager_, entry.asset, failed)) {
            RequestNext(key, entry);
        }
    });
}

void ComponentAssetLoader::RequestNext(const Key& key, Entry& entry) noexcept {
    entry.watch.Note(*manager_, entry.asset);
    entry.nextFailed = false;
    if (entry.nextSerial == 0) {
        ++stats_.refreshing;
    }

    // 기다리던 새 판이 있으면 버린다(그 callback은 순번이 달라 무동작이다).
    entry.nextSerial = nextSerial_++;
    auto ticket = RequestTicket(key, entry.nextSerial, entry.asset, entry.expectedType);
    if (!ticket) {
        entry.nextTicket = LoadTicket();
        FailNext(entry, ticket.Error(), "requested", false);
        return;
    }

    entry.nextTicket = Move(ticket.Value());
}

void ComponentAssetLoader::FailNext(Entry& entry, ErrorCode error, const char* reason,
                                    bool reported) noexcept {
    entry.nextSerial = 0;
    entry.nextFailed = true;
    --stats_.refreshing;
    ReportFailedVersion(entry, error, reason, reported);
}

void ComponentAssetLoader::KeepCurrentVersion(const ComponentAssetReady& ready,
                                              ErrorCode error) noexcept {
    if (ready.refreshed) {
        unreadError_ = error;
    }
}

void ComponentAssetLoader::ReportFailedVersion(const Entry& entry, ErrorCode error,
                                               const char* reason, bool reported) const noexcept {
    // 그만둔 새 판은 실패가 아니다.
    if (error == ErrorCode::Cancelled) {
        return;
    }

    if (reported) {
        Log::Info(LogComponentAssetLoader,
                  "The new version of asset {Asset} could not be {Reason}: {Error}; components "
                  "keep the current version",
                  entry.asset, StringView(reason), ErrorCodeName(error));
        return;
    }

    Log::Error(LogComponentAssetLoader,
               "The new version of asset {Asset} could not be {Reason}: {Error}; components keep "
               "the current version",
               entry.asset, StringView(reason), ErrorCodeName(error));
}

void ComponentAssetLoader::Drop(const Entry& entry) noexcept {
    if (entry.state == EntryState::Pending) {
        --stats_.pending;
    } else if (entry.state == EntryState::Held) {
        --stats_.held;
        ReleaseHolder(entry.object);
    }

    if (entry.nextSerial != 0) {
        --stats_.refreshing;
    }
}

const SharedPtr<ComponentAssetShared>*
ComponentAssetLoader::FindSharedValue(ObjectHandle object, const void* type) const noexcept {
    const SharedObject* found = object.IsNull() ? nullptr : shared_.Find(object);
    if (found == nullptr) {
        return nullptr;
    }

    for (const SharedValue& value : found->values) {
        if (value.type == type) {
            return &value.value;
        }
    }

    return nullptr;
}

Result<void> ComponentAssetLoader::AddSharedValue(ObjectHandle object, const void* type,
                                                  SharedPtr<ComponentAssetShared> value) noexcept {
    if (object.IsNull() || !value) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // holder가 없는 객체에 넣으면 놓을 자리가 없다(33.5절 — 수명은 그 객체를 쥔 항목).
    SharedObject* found = shared_.Find(object);
    if (found == nullptr || found->holders == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (FindSharedValue(object, type) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto pushed = found->values.TryPushBack(SharedValue{type, Move(value)}); !pushed) {
        return pushed;
    }

    ++stats_.sharedValues;
    return Result<void>::Success();
}

void ComponentAssetLoader::AddHolder(Entry& entry) noexcept {
    if (entry.object.IsNull()) {
        return;
    }

    auto added = shared_.FindOrAddWith(entry.object, [this]() noexcept {
        return Result<SharedObject>::Success(SharedObject(allocator_));
    });
    if (!added) {
        // holder가 아니면 그 통지의 공유 값 넣기가 NotFound다. 원인을 여기서 남긴다.
        Log::Warning(LogComponentAssetLoader, "Asset {Asset} cannot hold shared values: {Error}",
                     entry.asset, ErrorCodeName(added.Error()));
        entry.object = ObjectHandle();
        return;
    }

    ++added.Value().value->holders;
}

void ComponentAssetLoader::ReleaseHolder(ObjectHandle object) noexcept {
    SharedObject* found = object.IsNull() ? nullptr : shared_.Find(object);
    if (found == nullptr || --found->holders != 0) {
        return;
    }

    // 그 객체를 쥔 항목이 더 없다 — 공유 값을 놓는다(컴포넌트가 가져간 원천은 컴포넌트가 쥔다).
    stats_.sharedValues -= static_cast<uint32>(found->values.Size());
    (void)shared_.Erase(object);
}

SharedPtr<ComponentAssetShared>
ComponentAssetLoader::FindObjectSharedValue(ObjectHandle object, const void* type) const noexcept {
    if (object.IsNull()) {
        return SharedPtr<ComponentAssetShared>();
    }

    const WeakPtr<ComponentAssetShared>* found = objectShared_.Find(ObjectSharedKey{object, type});
    return found != nullptr ? found->Lock() : SharedPtr<ComponentAssetShared>();
}

Result<void>
ComponentAssetLoader::AddObjectSharedValue(ObjectHandle object, const void* type,
                                           const SharedPtr<ComponentAssetShared>& value,
                                           bool replaces) noexcept {
    if (object.IsNull() || !value) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 가진 쪽이 모두 사라진 값을 치운다(표는 쓰이는 의존 객체 수만큼만 남는다).
    auto swept = objectShared_.EraseIf(
        [](const ObjectSharedKey&, const WeakPtr<ComponentAssetShared>& weak) noexcept {
            return weak.IsExpired();
        });
    (void)swept;
    const ObjectSharedKey key{object, type};
    if (WeakPtr<ComponentAssetShared>* found = objectShared_.Find(key)) {
        if (!replaces) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        *found = WeakPtr<ComponentAssetShared>(value);
        return Result<void>::Success();
    }

    auto inserted = objectShared_.Insert(key, WeakPtr<ComponentAssetShared>(value));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Result<bool> ComponentAssetLoader::AcquireResident(ObjectHandle component, uint32 slot,
                                                   AssetId asset, ComponentAssetReadyFn ready,
                                                   ComponentAssetReady& out) noexcept {
    if (component.IsNull() || asset.IsNull() || ready == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (closed_ || !inbox_) {
        return Result<bool>::Failure(ErrorCode::ShuttingDown);
    }

    Release(component, slot);
    if (manager_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    // 새 판이 와도 Request한 항목처럼 따라간다(RequestChangedAssets).
    AssetVersionWatch watch;
    watch.Note(*manager_, asset);
    auto lease = manager_->AcquireResidentLease(asset);
    if (!lease) {
        // 편집기에서는 처음 쓰는 에셋이 아직 로더 테이블에 없다(NotFound). 정말 없는 에셋인지는
        // 뒤에 부르는 Request가 가린다.
        const ErrorCode error = lease.Error();
        return error == ErrorCode::NotReady || error == ErrorCode::NotFound
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(error);
    }

    const Key key{component, slot};
    Entry entry;
    entry.serial = nextSerial_++;
    entry.state = EntryState::Held;
    entry.asset = asset;
    entry.object = lease.Value().Object();
    entry.ready = ready;
    entry.watch = watch;
    entry.lease = Move(lease.Value());
    if (auto inserted = entries_.Insert(key, Move(entry)); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    Entry* stored = entries_.Find(key);
    AddHolder(*stored);
    ++stats_.requests;
    ++stats_.held;
    out = ComponentAssetReady();
    out.world = world_;
    out.loader = this;
    out.allocator = &allocator_;
    out.component = component;
    out.slot = slot;
    out.asset = asset;
    out.manager = manager_;
    out.lease = &stored->lease;
    out.object = stored->lease.Object();
    return Result<bool>::Success(true);
}

void ComponentAssetLoader::Release(ObjectHandle component, uint32 slot) noexcept {
    const Key key{component, slot};
    Entry* entry = entries_.Find(key);
    if (entry == nullptr) {
        return;
    }

    Drop(*entry);
    (void)entries_.Erase(key);
}

void ComponentAssetLoader::ReleaseAll(ObjectHandle component) noexcept {
    if (component.IsNull() || entries_.IsEmpty()) {
        return;
    }

    auto erased = entries_.EraseIf([this, component](const Key& key, const Entry& entry) noexcept {
        if (key.component != component) {
            return false;
        }

        Drop(entry);
        return true;
    });
    // 통지 함수 안에서 부르면 순회 중이 아니므로 Busy가 나지 않는다(이 함수만 순회한다).
    (void)erased;
}

const AssetLease* ComponentAssetLoader::FindLease(ObjectHandle component,
                                                  uint32 slot) const noexcept {
    const Entry* entry = entries_.Find(Key{component, slot});
    if (entry == nullptr || entry->state != EntryState::Held || !entry->lease.IsValid()) {
        return nullptr;
    }

    return &entry->lease;
}

bool ComponentAssetLoader::IsPending(ObjectHandle component, uint32 slot) const noexcept {
    const Entry* entry = entries_.Find(Key{component, slot});
    return entry != nullptr && entry->state == EntryState::Pending;
}

ComponentAssetLoaderStats ComponentAssetLoader::Stats() const noexcept {
    ComponentAssetLoaderStats stats = stats_;
    objectShared_.ForEach(
        [&stats](const ObjectSharedKey&, const WeakPtr<ComponentAssetShared>& weak) noexcept {
            stats.objectSharedValues += weak.IsExpired() ? 0 : 1;
        });
    return stats;
}

void ComponentAssetLoader::OnReady(Key key, uint64 serial, Result<AssetLease> lease,
                                   bool reported) noexcept {
    Entry* entry = entries_.Find(key);
    // 교체·해제된 옛 요청의 callback(Cancelled·늦은 성공)은 버린다(받은 lease는 여기서 놓인다).
    const bool refreshed = entry != nullptr && entry->nextSerial == serial;
    if (entry == nullptr ||
        (!refreshed && (entry->serial != serial || entry->state != EntryState::Pending))) {
        ++stats_.staleNotices;
        return;
    }

    // 로드하는 동안 에셋이 또 바뀌었거나 실패의 까닭이 고쳐졌을 수 있다.
    recheck_ = true;
    // 새 판이면 옛 lease와 공유 값을 통지가 끝날 때까지 쥔다(통지 함수가 사본을 바꾸기 전이다).
    AssetLease oldLease;
    ObjectHandle oldObject;
    if (refreshed) {
        LoadTicket ticket = Move(entry->nextTicket);
        entry->nextTicket = LoadTicket();
        if (!lease) {
            FailNext(*entry, lease.Error(), "loaded", reported);
            return;
        }

        entry->nextSerial = 0;
        --stats_.refreshing;
        entry->serial = serial;
        entry->ticket = Move(ticket);
        if (entry->state == EntryState::Held) {
            oldLease = Move(entry->lease);
            oldObject = entry->object;
            --stats_.held;
        }
    } else {
        --stats_.pending;
    }

    ComponentAssetReady ready;
    ready.world = world_;
    ready.loader = this;
    ready.allocator = &allocator_;
    ready.component = key.component;
    ready.slot = key.slot;
    ready.asset = entry->asset;
    ready.refreshed = refreshed;
    const ComponentAssetReadyFn notify = entry->ready;
    // 통지 동안 lease는 지역 값이다(통지 함수가 Request·Release로 표를 바꿔도 안전 — 33.3절 2).
    AssetLease local;
    if (lease) {
        local = Move(lease.Value());
        entry->state = EntryState::Held;
        entry->object = local.Object();
        AddHolder(*entry);
        ++stats_.held;
        ready.manager = manager_;
        ready.lease = &local;
        ready.object = local.Object();
    } else {
        entry->state = EntryState::Failed;
        ++stats_.failed;
        ready.error = lease.Error();
    }

    unreadError_ = ErrorCode::None;
    notify(ready);
    Entry* unread = unreadError_ != ErrorCode::None ? entries_.Find(key) : nullptr;
    if (unread != nullptr && unread->serial == serial) {
        // 컴포넌트가 옛 사본을 뒀으므로 옛 판으로 돌아간다(앞이 실패였으면 다시 실패다).
        ReportFailedVersion(*unread, unreadError_, "read", false);
        ReleaseHolder(unread->object);
        unread->nextFailed = true;
        unread->object = oldObject;
        unread->lease = Move(oldLease);
        unread->state = unread->lease.IsValid() ? EntryState::Held : EntryState::Failed;
        stats_.held -= unread->state == EntryState::Failed ? 1u : 0u;
        return;
    }

    ReleaseHolder(oldObject);
    if (!local.IsValid()) {
        return;
    }

    // 항목이 그대로면 lease를 돌려놓는다. 통지 함수가 그 slot을 놓았거나 바꿨으면 여기서 놓인다.
    if (Entry* after = entries_.Find(key); after != nullptr && after->serial == serial) {
        after->lease = Move(local);
    }
}

} // namespace rocks
