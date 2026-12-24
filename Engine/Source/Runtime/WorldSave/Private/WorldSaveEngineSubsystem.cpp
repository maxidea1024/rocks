#include <WorldSave/WorldSaveEngineSubsystem.h>

#include "PendingWorldRestore.h"
#include "SavedWorldFormat.h"
#include "WorldSaveLog.h"

#include <EngineAssets/EngineAssetsSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::WorldSaveEngineSubsystem)

namespace rocks {

using namespace world_save;

// 올리는 중인 Restore다. 에셋 콜백과 함께 쥔다.
struct WorldSaveEngineSubsystem::Loading {
    explicit Loading(Allocator& allocator) noexcept : tickets(allocator) {
    }

    UniquePtr<PendingWorldRestore> restore;
    WorldRestoreCallback callback;
    Array<LoadTicket> tickets;
    // 아직 끝나지 않은 prefab 수다.
    usize waiting = 0;
};

WorldSaveEngineSubsystem::WorldSaveEngineSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), cancelled_(allocator) {
}

WorldSaveEngineSubsystem::~WorldSaveEngineSubsystem() = default;

EngineSubsystemType WorldSaveEngineSubsystem::Type() noexcept {
    static const SubsystemKey optional[] = {SubsystemKeyOf<EngineAssetsSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<WorldSaveEngineSubsystem>();
    type.name = "WorldSaveEngine";
    type.optionalDependencies = optional;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<WorldSaveEngineSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> WorldSaveEngineSubsystem::Initialize(Engine& engine) noexcept {
    engine_ = &engine;
    return Result<void>::Success();
}

void WorldSaveEngineSubsystem::OnFrameBegin(Engine&) noexcept {
    // 콜백이 새 Restore를 부를 수 있으므로 먼저 떼어 낸다.
    Array<WorldRestoreCallback> cancelled = Move(cancelled_);
    cancelled_ = Array<WorldRestoreCallback>(allocator_);
    SharedPtr<Loading> finished;
    if (loading_.Get() != nullptr && loading_->waiting == 0) {
        finished = Move(loading_);
        loading_ = {};
        pending_ = Move(finished->restore);
    }

    for (WorldRestoreCallback& callback : cancelled) {
        callback(Result<void>::Failure(ErrorCode::Cancelled));
    }

    if (finished.Get() != nullptr) {
        finished->callback(Result<void>::Success());
    }
}

void WorldSaveEngineSubsystem::BeginShutdown(Engine& engine) noexcept {
    // 이 뒤로는 새 Restore를 받지 않는다. 프레임이 더 없으므로 콜백을 지금 부른다.
    engine_ = nullptr;
    CancelRestore();
    OnFrameBegin(engine);
}

void WorldSaveEngineSubsystem::Deinitialize(Engine&) noexcept {
    // 시작에 실패한 엔진은 BeginShutdown 없이 정리한다.
    engine_ = nullptr;
    CancelRestore();
    cancelled_.Reset();
}

Result<void> WorldSaveEngineSubsystem::Restore(const SaveData& data,
                                               WorldRestoreCallback&& callback) noexcept {
    if (!callback) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (engine_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    auto made = SharedPtr<Loading>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const SharedPtr<Loading> loading = Move(made.Value());
    auto restore = UniquePtr<PendingWorldRestore>::TryMake(allocator_, allocator_);
    if (!restore) {
        return Result<void>::Failure(restore.Error());
    }

    loading->restore = Move(restore.Value());
    Array<Guid> levels(allocator_);
    if (auto listed = data.ListWorldStates(levels); !listed) {
        return listed;
    }

    Array<Guid> prefabs(allocator_);
    for (const Guid& level : levels) {
        PendingWorldRestore::Entry entry(allocator_);
        entry.level = level;
        if (auto copied = data.ReadWorldState(level, entry.bytes); !copied) {
            return copied;
        }

        auto saved = ReadSavedWorld(allocator_, entry.bytes.View());
        if (!saved) {
            Log::Error(LogWorldSave,
                       "The saved world state of level {Level} could not be read: {Error}", level,
                       ErrorCodeName(saved.Error()));
            return Result<void>::Failure(saved.Error());
        }

        HashSet<Guid> known(allocator_);
        for (const SavedSpawn& spawn : saved.Value().spawned) {
            if (spawn.kind != SavedSpawnKind::Prefab || known.Contains(spawn.source)) {
                continue;
            }

            if (auto added = known.Add(spawn.source); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto pushed = prefabs.TryPushBack(spawn.source); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = loading->restore->entries.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    // 여기서 실패하면 loading을 놓으면서 요청도 함께 취소된다.
    if (auto requested = RequestPrefabs(loading, prefabs); !requested) {
        loading->tickets.Reset();
        return requested;
    }

    if (auto reserved = cancelled_.TryEnsureCapacity(cancelled_.Size() + 1); !reserved) {
        loading->tickets.Reset();
        return reserved;
    }

    CancelRestore();
    loading->callback = Move(callback);
    loading_ = loading;
    return Result<void>::Success();
}

Result<void> WorldSaveEngineSubsystem::RequestPrefabs(const SharedPtr<Loading>& loading,
                                                      const Array<Guid>& prefabs) noexcept {
    auto* assets = engine_->GetSubsystem<EngineAssetsSubsystem>();
    if (assets == nullptr || prefabs.IsEmpty()) {
        return Result<void>::Success();
    }

    AssetManager& manager = assets->Manager();
    for (const Guid& prefab : prefabs) {
        AssetRequest request;
        request.id = AssetId{prefab};
        auto ticket = manager.RequestAsset(request);
        if (!ticket) {
            if (ticket.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ticket.Error());
            }

            // 콘텐츠에서 빠진 prefab이다. 만들 때 Error를 남기고 기록은 지킨다.
            Log::Warning(LogWorldSave,
                         "The saved prefab {Prefab} cannot be loaded: {Error}. Its actors stay in "
                         "the saved state",
                         prefab, ErrorCodeName(ticket.Error()));
            continue;
        }

        auto ready = AssetReadyCallback::TryCreate(
            allocator_,
            [loading, prefab](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
                --loading->waiting;
                if (!lease) {
                    if (lease.Error() != ErrorCode::Cancelled) {
                        Log::Warning(LogWorldSave,
                                     "The saved prefab {Prefab} cannot be loaded: {Error}. Its "
                                     "actors stay in the saved state",
                                     prefab, ErrorCodeName(lease.Error()));
                    }

                    return;
                }

                // 취소됐으면 restore가 없다.
                if (loading->restore.Get() == nullptr) {
                    return;
                }

                if (auto held = loading->restore->prefabs.TryPushBack(Move(lease.Value())); !held) {
                    Log::Warning(LogWorldSave, "The saved prefab {Prefab} cannot be held: {Error}",
                                 prefab, ErrorCodeName(held.Error()));
                }
            });
        if (!ready) {
            return Result<void>::Failure(ready.Error());
        }

        if (auto reserved = loading->tickets.TryEnsureCapacity(loading->tickets.Size() + 1);
            !reserved) {
            return reserved;
        }

        if (auto registered = manager.OnReady(ticket.Value(), TaskLane::Game, Move(ready.Value()));
            !registered) {
            return registered;
        }

        ++loading->waiting;
        (void)loading->tickets.TryPushBack(Move(ticket.Value()));
    }

    return Result<void>::Success();
}

void WorldSaveEngineSubsystem::StopLoading() noexcept {
    // 티켓을 놓으면 에셋 콜백이 Cancelled로 끝나고 나머지 보유도 풀린다.
    loading_->tickets.Reset();
    loading_->restore.Reset();
    if (auto kept = cancelled_.TryPushBack(Move(loading_->callback)); !kept) {
        Log::Error(LogWorldSave, "A cancelled restore could not be reported: {Error}",
                   ErrorCodeName(kept.Error()));
    }

    loading_ = {};
}

void WorldSaveEngineSubsystem::CancelRestore() noexcept {
    if (loading_.Get() != nullptr) {
        StopLoading();
    }

    pending_.Reset();
}

UniquePtr<PendingWorldRestore> WorldSaveEngineSubsystem::TakePending() noexcept {
    return Move(pending_);
}

void WorldSaveEngineSubsystem::GiveBack(UniquePtr<PendingWorldRestore>&& pending) noexcept {
    UniquePtr<PendingWorldRestore> given = Move(pending);
    if (engine_ != nullptr && loading_.Get() == nullptr && pending_.Get() == nullptr) {
        pending_ = Move(given);
    }
}

} // namespace rocks
