#include "ParameterCollectionValues.h"

#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/FindAssetManager.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ParameterCollectionSubsystem)

// 파라미터 컬렉션의 World 값이다(Docs/Design/MaterialSystem 9.8절).
namespace rocks {

namespace parameter_collection_subsystem_file {

namespace {

constexpr LogCategory LogParameterCollection{"WorldIntegration.ParameterCollection"};

// 에셋을 읽기 전에 Set으로 정한 값이다.
struct AssignedValue {
    Name name;
    bool vector = false;
    LinearColor value;
};

} // namespace

} // namespace parameter_collection_subsystem_file

// 컬렉션 하나다. Unused·Loading이면 읽은 값이 없고, Failed면 error가 까닭이다. Ready인데 serial이
// 0이 아니면 다시 저장한 판을 읽는 중이다.
struct ParameterCollectionSubsystem::Entry {
    Entry(Allocator& allocator, AssetId id) noexcept
        : asset(id), values(allocator), assigned(allocator), observers(allocator) {
    }

    AssetId asset;
    ParameterCollectionState state = ParameterCollectionState::Unused;
    ErrorCode error = ErrorCode::None;
    // Failed를 이미 알렸다(Ready가 되면 지운다).
    bool failedNotified = false;
    // 다시 저장한 판을 읽지 못해 옛 판을 쓴다.
    bool refreshFailed = false;
    // 진행 중인 요청이다. 0이면 없다.
    uint64 serial = 0;
    LoadTicket ticket;
    AssetVersionWatch watch;
    AssetLease lease;
    ParameterCollectionValues values;
    // Loading과 Failed에서만 쓴다. 이름과 종류가 같은 것은 하나다.
    Array<parameter_collection_subsystem_file::AssignedValue> assigned;
    MulticastDelegate<void(const ParameterCollectionChange&)> observers;
};

ParameterCollectionSubsystem::ParameterCollectionSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

ParameterCollectionSubsystem::~ParameterCollectionSubsystem() {
    // Initialize가 실패했거나 Deinitialize 없이 파괴되어도 늦은 통지가 이 객체를 부르지 않는다.
    if (inbox_) {
        inbox_->owner = nullptr;
    }
}

WorldSubsystemType ParameterCollectionSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ParameterCollectionSubsystem>();
    type.name = "ParameterCollections";
    type.shouldCreate = &WorldSubsystemWithPreview;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ParameterCollectionSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> ParameterCollectionSubsystem::Initialize(World& world) noexcept {
    auto inbox = SharedPtr<Inbox>::TryMake(allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->owner = this;
    if (manager_ == nullptr) {
        manager_ = FindAssetManager(world);
    }

    return Result<void>::Success();
}

void ParameterCollectionSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    if (inbox_) {
        inbox_->owner = nullptr;
    }

    // 티켓을 놓으면 AssetManager가 다음 Pump에 Cancelled를 보내지만 inbox가 닫혀 무동작이다.
    entries_.Clear();
}

Result<void> ParameterCollectionSubsystem::BindManager(AssetManager& manager) noexcept {
    if (manager_ != nullptr && manager_ != &manager) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    manager_ = &manager;
    return Result<void>::Success();
}

Result<void> ParameterCollectionSubsystem::CheckUsable(AssetId collection) const noexcept {
    if (collection.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!inbox_ || inbox_->owner == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    return manager_ != nullptr ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> ParameterCollectionSubsystem::CheckName(Name parameter) const noexcept {
    if (!parameter.IsValid() || parameter.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NamePool* const names = manager_->Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto lease = names->Acquire(parameter);
    if (lease) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(lease.Error() == ErrorCode::StaleHandle ? ErrorCode::WrongContext
                                                                         : lease.Error());
}

ParameterCollectionSubsystem::Entry*
ParameterCollectionSubsystem::Find(AssetId collection) const noexcept {
    const UniquePtr<Entry>* const found = entries_.Find(collection);
    return found != nullptr ? found->Get() : nullptr;
}

Result<ParameterCollectionSubsystem::Entry*>
ParameterCollectionSubsystem::FindOrAdd(AssetId collection) noexcept {
    if (Entry* const found = Find(collection)) {
        return Result<Entry*>::Success(found);
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_, collection);
    if (!made) {
        return Result<Entry*>::Failure(made.Error());
    }

    Entry* const entry = made.Value().Get();
    if (auto inserted = entries_.Insert(collection, Move(made.Value())); !inserted) {
        return Result<Entry*>::Failure(inserted.Error());
    }

    return Result<Entry*>::Success(entry);
}

Result<ParameterCollectionSubsystem::Entry*>
ParameterCollectionSubsystem::FindReady(AssetId collection) const noexcept {
    if (auto usable = CheckUsable(collection); !usable) {
        return Result<Entry*>::Failure(usable.Error());
    }

    Entry* const entry = Find(collection);
    if (entry != nullptr && entry->state == ParameterCollectionState::Failed) {
        return Result<Entry*>::Failure(entry->error);
    }

    return entry != nullptr && entry->state == ParameterCollectionState::Ready
               ? Result<Entry*>::Success(entry)
               : Result<Entry*>::Failure(ErrorCode::NotReady);
}

Result<uint32> ParameterCollectionSubsystem::FindParameter(const Entry& entry, Name parameter,
                                                           bool vector) const noexcept {
    auto found = entry.values.Find(parameter, vector);
    if (!found && found.Error() == ErrorCode::NotFound) {
        // 다른 pool의 이름은 어느 것과도 같지 않다. 없는 이름과 구별해 알린다.
        if (auto named = CheckName(parameter); !named) {
            return Result<uint32>::Failure(named.Error());
        }
    }

    return found;
}

Result<ParameterCollectionState> ParameterCollectionSubsystem::Use(AssetId collection) noexcept {
    if (auto usable = CheckUsable(collection); !usable) {
        return Result<ParameterCollectionState>::Failure(usable.Error());
    }

    auto found = FindOrAdd(collection);
    if (!found) {
        return Result<ParameterCollectionState>::Failure(found.Error());
    }

    Entry& entry = *found.Value();
    if (entry.state == ParameterCollectionState::Unused ||
        entry.state == ParameterCollectionState::Failed) {
        if (auto started = Start(entry); !started) {
            Fail(entry, started.Error());
            return Result<ParameterCollectionState>::Failure(started.Error());
        }

        if (entry.state == ParameterCollectionState::Ready) {
            NotifyAll(entry, ParameterCollectionChangeKind::Ready);
        }
    }

    return Result<ParameterCollectionState>::Success(entry.state);
}

ParameterCollectionState ParameterCollectionSubsystem::State(AssetId collection) const noexcept {
    const Entry* const entry = Find(collection);
    return entry != nullptr ? entry->state : ParameterCollectionState::Unused;
}

Result<void> ParameterCollectionSubsystem::SetScalar(AssetId collection, Name parameter,
                                                     float value) noexcept {
    return Set(collection, parameter, false, LinearColor(value, 0.0f, 0.0f, 0.0f));
}

Result<void> ParameterCollectionSubsystem::SetVector(AssetId collection, Name parameter,
                                                     const LinearColor& value) noexcept {
    return Set(collection, parameter, true, value);
}

Result<void> ParameterCollectionSubsystem::Set(AssetId collection, Name parameter, bool vector,
                                               const LinearColor& value) noexcept {
    if (auto usable = CheckUsable(collection); !usable) {
        return usable;
    }

    if (auto named = CheckName(parameter); !named) {
        return named;
    }

    auto found = FindOrAdd(collection);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Entry& entry = *found.Value();
    const bool starts = entry.state == ParameterCollectionState::Unused;
    if (starts) {
        if (auto started = Start(entry); !started) {
            Fail(entry, started.Error());
            return started;
        }
    }

    if (entry.state == ParameterCollectionState::Failed) {
        return Result<void>::Failure(entry.error);
    }

    if (entry.state == ParameterCollectionState::Loading) {
        for (auto& assigned : entry.assigned) {
            if (assigned.name == parameter && assigned.vector == vector) {
                assigned.value = value;
                return Result<void>::Success();
            }
        }

        return entry.assigned.TryPushBack(
            parameter_collection_subsystem_file::AssignedValue{parameter, vector, value});
    }

    auto place = FindParameter(entry, parameter, vector);
    const bool changed = place && entry.values.Write(place.Value(), value);
    if (starts) {
        // 값을 넣은 뒤의 Ready 하나로 알린다. 이름이 틀렸어도 컬렉션은 쓸 수 있게 됐다.
        NotifyAll(entry, ParameterCollectionChangeKind::Ready);
    } else if (changed) {
        const Span<const Name> names(&parameter, 1);
        ParameterCollectionChange change;
        change.collection = collection;
        change.kind = ParameterCollectionChangeKind::Values;
        (vector ? change.vectors : change.scalars) = names;
        entry.observers.Broadcast(change);
    }

    return place ? Result<void>::Success() : Result<void>::Failure(place.Error());
}

Result<LinearColor> ParameterCollectionSubsystem::Get(AssetId collection, Name parameter,
                                                      bool vector) const noexcept {
    auto entry = FindReady(collection);
    if (!entry) {
        return Result<LinearColor>::Failure(entry.Error());
    }

    auto place = FindParameter(*entry.Value(), parameter, vector);
    return place ? Result<LinearColor>::Success(entry.Value()->values.Read(place.Value()))
                 : Result<LinearColor>::Failure(place.Error());
}

Result<float> ParameterCollectionSubsystem::GetScalar(AssetId collection,
                                                      Name parameter) const noexcept {
    auto value = Get(collection, parameter, false);
    return value ? Result<float>::Success(value.Value().r) : Result<float>::Failure(value.Error());
}

Result<LinearColor> ParameterCollectionSubsystem::GetVector(AssetId collection,
                                                            Name parameter) const noexcept {
    return Get(collection, parameter, true);
}

Result<void> ParameterCollectionSubsystem::ResetValues(AssetId collection) noexcept {
    if (collection.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Entry* const entry = Find(collection);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    if (entry->state != ParameterCollectionState::Ready) {
        entry->assigned.Clear();
        return Result<void>::Success();
    }

    // 알릴 이름을 먼저 모은다(할당이 실패하면 값은 그대로다). 알림마다 자기 목록이라, 알림 안에서
    // 값을 또 바꿔도 덮이지 않는다.
    Array<Name> scalars(allocator_);
    Array<Name> vectors(allocator_);
    const Span<const ParameterCollectionValues::Parameter> parameters = entry->values.Parameters();
    for (usize index = 0; index < parameters.Size(); ++index) {
        const ParameterCollectionValues::Parameter& parameter = parameters[index];
        if (!parameter.assigned || !entry->values.DiffersFromDefault(static_cast<uint32>(index))) {
            continue;
        }

        if (auto added = (parameter.vector ? vectors : scalars).TryPushBack(parameter.name);
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < parameters.Size(); ++index) {
        if (parameters[index].assigned) {
            (void)entry->values.Reset(static_cast<uint32>(index));
        }
    }

    if (!scalars.IsEmpty() || !vectors.IsEmpty()) {
        ParameterCollectionChange change;
        change.collection = collection;
        change.kind = ParameterCollectionChangeKind::Values;
        change.scalars = scalars.View();
        change.vectors = vectors.View();
        entry->observers.Broadcast(change);
    }

    return Result<void>::Success();
}

Result<Span<const Name>>
ParameterCollectionSubsystem::ScalarNames(AssetId collection) const noexcept {
    auto entry = FindReady(collection);
    return entry ? Result<Span<const Name>>::Success(entry.Value()->values.ScalarNames())
                 : Result<Span<const Name>>::Failure(entry.Error());
}

Result<Span<const Name>>
ParameterCollectionSubsystem::VectorNames(AssetId collection) const noexcept {
    auto entry = FindReady(collection);
    return entry ? Result<Span<const Name>>::Success(entry.Value()->values.VectorNames())
                 : Result<Span<const Name>>::Failure(entry.Error());
}

Result<ParameterCollectionObserverHandle>
ParameterCollectionSubsystem::AddObserver(AssetId collection,
                                          ParameterCollectionObserver observer) noexcept {
    using Added = Result<ParameterCollectionObserverHandle>;
    if (collection.IsNull() || !observer.IsBound()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (!inbox_ || inbox_->owner == nullptr) {
        return Added::Failure(ErrorCode::ShuttingDown);
    }

    auto entry = FindOrAdd(collection);
    if (!entry) {
        return Added::Failure(entry.Error());
    }

    auto added = entry.Value()->observers.TryAdd(Move(observer));
    if (!added) {
        return Added::Failure(added.Error());
    }

    return Added::Success(ParameterCollectionObserverHandle{collection, added.Value()});
}

void ParameterCollectionSubsystem::RemoveObserver(
    const ParameterCollectionObserverHandle& handle) noexcept {
    if (Entry* const entry = Find(handle.collection)) {
        (void)entry->observers.Remove(handle.observer);
    }
}

Result<ParameterCollectionConstants>
ParameterCollectionSubsystem::Constants(AssetId collection) const noexcept {
    auto entry = FindReady(collection);
    if (!entry) {
        return Result<ParameterCollectionConstants>::Failure(entry.Error());
    }

    const ParameterCollectionValues& values = entry.Value()->values;
    return Result<ParameterCollectionConstants>::Success(
        ParameterCollectionConstants{values.Vectors(), values.Layout(), values.Version()});
}

void ParameterCollectionSubsystem::ForEachConstants(
    void (*visit)(void* context, AssetId collection, const ParameterCollectionConstants& constants),
    void* context) const noexcept {
    entries_.ForEach([&](const AssetId& collection, const UniquePtr<Entry>& entry) noexcept {
        if (entry->state == ParameterCollectionState::Ready) {
            const ParameterCollectionValues& values = entry->values;
            visit(
                context, collection,
                ParameterCollectionConstants{values.Vectors(), values.Layout(), values.Version()});
        }
    });
}

Result<void> ParameterCollectionSubsystem::Start(Entry& entry) noexcept {
    entry.watch.Note(*manager_, entry.asset);
    auto lease = manager_->AcquireResidentLease(entry.asset);
    if (lease) {
        // 다시 읽기를 기다리던 요청이 있으면 그 결과는 필요 없다.
        entry.serial = 0;
        entry.ticket = LoadTicket();
        return Fill(entry, Move(lease.Value()));
    }

    // 편집기에서는 처음 쓰는 에셋이 아직 로더 테이블에 없다(NotFound). 정말 없는 에셋인지는 요청이
    // 가린다.
    if (lease.Error() != ErrorCode::NotReady && lease.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(lease.Error());
    }

    if (auto requested = RequestTicket(entry); !requested) {
        return requested;
    }

    entry.state = ParameterCollectionState::Loading;
    return Result<void>::Success();
}

Result<void> ParameterCollectionSubsystem::RequestTicket(Entry& entry) noexcept {
    entry.serial = 0;
    entry.ticket = LoadTicket();
    AssetRequest request;
    request.id = entry.asset;
    request.expectedType = GeneratedType<ParameterCollection>::Id();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    const uint64 serial = ++lastSerial_;
    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [inbox = inbox_, asset = entry.asset, serial](Result<AssetLease> lease,
                                                                  const AssetDiagnostic&) noexcept {
            // World가 끝난 뒤면 받은 lease를 놓기만 한다.
            if (inbox->owner != nullptr) {
                inbox->owner->OnLoaded(asset, serial, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto registered = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !registered) {
        return registered;
    }

    entry.serial = serial;
    entry.ticket = Move(ticket.Value());
    return Result<void>::Success();
}

Result<void> ParameterCollectionSubsystem::Read(const AssetLease& lease,
                                                ParameterCollectionValues& out) noexcept {
    FlattenedParameterCollection flat(allocator_);
    ObjectRegistry& registry = manager_->Registry();
    Result<void> flattened = Result<void>::Failure(ErrorCode::NotReady);
    auto opened = manager_->With(lease, [&](ObjectHandle object) noexcept {
        flattened = FlattenParameterCollection(registry, registry.OwnerAccess(), object, flat);
    });
    if (!opened) {
        return opened;
    }

    return flattened ? out.Build(Move(flat)) : Move(flattened);
}

Result<void> ParameterCollectionSubsystem::Fill(Entry& entry, AssetLease&& lease) noexcept {
    ParameterCollectionValues values(allocator_);
    if (auto read = Read(lease, values); !read) {
        return read;
    }

    for (const auto& assigned : entry.assigned) {
        auto place = values.Find(assigned.name, assigned.vector);
        if (place) {
            (void)values.Write(place.Value(), assigned.value);
        } else {
            WarnDropped(entry.asset, assigned.name, place.Error());
        }
    }

    values.SetVersion(entry.values.Version() + 1);
    entry.values = Move(values);
    entry.assigned.Clear();
    entry.lease = Move(lease);
    entry.state = ParameterCollectionState::Ready;
    entry.error = ErrorCode::None;
    entry.failedNotified = false;
    entry.refreshFailed = false;
    return Result<void>::Success();
}

Result<bool> ParameterCollectionSubsystem::Replace(Entry& entry, AssetLease&& lease) noexcept {
    ParameterCollectionValues values(allocator_);
    if (auto read = Read(lease, values); !read) {
        return Result<bool>::Failure(read.Error());
    }

    const Span<const ParameterCollectionValues::Parameter> parameters = entry.values.Parameters();
    for (usize index = 0; index < parameters.Size(); ++index) {
        const ParameterCollectionValues::Parameter& parameter = parameters[index];
        if (!parameter.assigned) {
            continue;
        }

        auto place = values.Find(parameter.name, parameter.vector);
        if (place) {
            (void)values.Write(place.Value(), entry.values.Read(static_cast<uint32>(index)));
        } else {
            WarnDropped(entry.asset, parameter.name, place.Error());
        }
    }

    const bool changed = !values.SameAs(entry.values);
    if (!changed) {
        // 알리지 않으므로 밖에 준 이름 목록이 그대로 유효해야 한다.
        values.SwapNames(entry.values);
    }

    values.SetVersion(entry.values.Version() + 1);
    entry.values = Move(values);
    entry.lease = Move(lease);
    entry.refreshFailed = false;
    return Result<bool>::Success(changed);
}

void ParameterCollectionSubsystem::KeepCurrentVersion(Entry& entry, ErrorCode error) noexcept {
    entry.refreshFailed = true;
    Log::Error(parameter_collection_subsystem_file::LogParameterCollection,
               "The new version of parameter collection {Asset} could not be read: {Error}; the "
               "world keeps the current version",
               entry.asset, ErrorCodeName(error));
}

void ParameterCollectionSubsystem::Fail(Entry& entry, ErrorCode error) noexcept {
    entry.state = ParameterCollectionState::Failed;
    entry.error = error;
    if (entry.failedNotified) {
        return;
    }

    entry.failedNotified = true;
    Log::Error(parameter_collection_subsystem_file::LogParameterCollection,
               "Parameter collection {Asset} could not be read: {Error}", entry.asset,
               ErrorCodeName(error));
    ParameterCollectionChange change;
    change.collection = entry.asset;
    change.kind = ParameterCollectionChangeKind::Failed;
    entry.observers.Broadcast(change);
}

void ParameterCollectionSubsystem::OnLoaded(AssetId collection, uint64 serial,
                                            Result<AssetLease> lease) noexcept {
    Entry* const entry = Find(collection);
    // 바꾼 옛 요청의 통지(Cancelled, 늦은 성공)는 버린다.
    if (entry == nullptr || entry->serial != serial) {
        return;
    }

    // 티켓은 이 함수가 끝날 때 놓는다. 읽는 동안 에셋이 또 바뀌었을 수 있다.
    const LoadTicket ticket = Move(entry->ticket);
    entry->ticket = LoadTicket();
    entry->serial = 0;
    recheck_ = true;
    if (entry->state == ParameterCollectionState::Ready) {
        auto replaced =
            lease ? Replace(*entry, Move(lease.Value())) : Result<bool>::Failure(lease.Error());
        if (!replaced) {
            KeepCurrentVersion(*entry, replaced.Error());
        } else if (replaced.Value()) {
            NotifyAll(*entry, ParameterCollectionChangeKind::Reloaded);
        }

        return;
    }

    auto filled = lease ? Fill(*entry, Move(lease.Value())) : Result<void>::Failure(lease.Error());
    if (!filled) {
        Fail(*entry, filled.Error());
        return;
    }

    NotifyAll(*entry, ParameterCollectionChangeKind::Ready);
}

void ParameterCollectionSubsystem::RequestChangedCollections() noexcept {
    if (!inbox_ || inbox_->owner == nullptr || manager_ == nullptr) {
        return;
    }

    // 한 번도 바꾸지 않은 AssetManager(게임)면 훑지 않는다.
    const uint64 completed = manager_->CompletedRefreshes();
    if (completed == 0 || (completed == seenRefreshes_ && !recheck_)) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    entries_.ForEach([this](const AssetId&, UniquePtr<Entry>& held) noexcept {
        Entry& entry = *held;
        const bool isReady = entry.state == ParameterCollectionState::Ready;
        const bool isFailed = entry.state == ParameterCollectionState::Failed;
        // 첫 읽기가 끝나지 않았으면 끝난 다음에 본다(OnLoaded가 recheck_를 세운다).
        if (!isReady && !isFailed) {
            return;
        }

        const bool failed = entry.serial == 0 && (isFailed || entry.refreshFailed);
        if (!entry.watch.NeedsRequest(*manager_, entry.asset, failed)) {
            return;
        }

        entry.watch.Note(*manager_, entry.asset);
        entry.refreshFailed = false;
        if (auto requested = RequestTicket(entry); !requested) {
            if (isReady) {
                KeepCurrentVersion(entry, requested.Error());
            } else {
                entry.error = requested.Error();
            }
        }
    });
}

void ParameterCollectionSubsystem::WarnDropped(AssetId collection, Name parameter,
                                               ErrorCode error) const noexcept {
    NamePool* const names = manager_->Registry().Names();
    auto text = names != nullptr ? names->Acquire(parameter)
                                 : Result<NameLease>::Failure(ErrorCode::NotFound);
    Log::Warning(parameter_collection_subsystem_file::LogParameterCollection,
                 "The world value of parameter {Parameter} was dropped: parameter collection "
                 "{Asset} has no parameter of that name and type ({Error})",
                 text ? text.Value().View() : StringView("<unknown>"), collection,
                 ErrorCodeName(error));
}

void ParameterCollectionSubsystem::NotifyAll(Entry& entry,
                                             ParameterCollectionChangeKind kind) noexcept {
    ParameterCollectionChange change;
    change.collection = entry.asset;
    change.kind = kind;
    // 알림 안에서는 새 판으로 바뀌지 않으므로(Pump에서만 온다) 목록이 그대로다.
    change.scalars = entry.values.ScalarNames();
    change.vectors = entry.values.VectorNames();
    entry.observers.Broadcast(change);
}

} // namespace rocks
