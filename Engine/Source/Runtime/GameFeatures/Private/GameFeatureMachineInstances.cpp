#include "GameFeatureMachine.h"
#include "GameFeaturesLog.h"

#include <Core/Error.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/World.h>

// 켜진 기능과 게임(GameInstance)과 그 World를 잇는다(Docs/Design/ModularGameplay 6.7·7.2절).
namespace rocks::detail {
namespace {

void Forget(Array<GameFeatureInstance*>& instances, const GameFeatureInstance& instance) noexcept {
    for (usize at = instances.Size(); at-- > 0;) {
        if (instances[at] == &instance) {
            (void)instances.TryRemoveAt(at);
        }
    }
}

} // namespace

Result<void> GameFeatureMachine::AddInstance(GameFeatureInstance& instance) noexcept {
    if (running_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 기능을 켜는 길이 할당에 실패하지 않게 자리를 먼저 잡는다.
    const usize needed = instances_.Size() + 1;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        if (auto reserved = record->instances.TryReserve(needed); !reserved) {
            return reserved;
        }
    }

    if (auto listed = instances_.TryPushBack(&instance); !listed) {
        return listed;
    }

    running_ = true;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        // 끄는 중인 기능은 이미 다른 instance에서 나갔다.
        if (record->state != GameFeatureState::Active || record->step != GameFeatureStep::None) {
            continue;
        }

        usize failed = 0;
        if (auto joined = Join(*record, instance, failed); !joined) {
            Log::Error(LogGameFeatures,
                       "{Feature} does not work in the game that just started: action {Action} "
                       "failed ({Error})",
                       record->name.View(), failed, ErrorCodeName(joined.Error()));
        }
    }

    running_ = false;
    return Result<void>::Success();
}

Result<void> GameFeatureMachine::OpenWorld(GameFeatureInstance& instance,
                                           bool netModeChanged) noexcept {
    if (running_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    running_ = true;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        // 앞 기능의 hook이 World를 없앴으면 열 것이 없다.
        if (instance.CurrentWorld() == nullptr) {
            break;
        }

        if (!record->instances.Contains(&instance)) {
            continue;
        }

        if (netModeChanged) {
            for (const UniquePtr<GameFeatureActionRun>& run : record->runs) {
                run->OnInstanceNetModeChanged(instance);
            }
        }

        usize failed = 0;
        auto added = AddWorld(*record, instance, failed);
        if (added) {
            continue;
        }

        Log::Error(LogGameFeatures,
                   "{Feature} does not work in this game any more: action {Action} failed in the "
                   "world that just opened ({Error})",
                   record->name.View(), failed, ErrorCodeName(added.Error()));
        // hook이 부른 로그인이 떠나는 기능에 오지 않게 먼저 뺀다.
        Forget(record->instances, instance);
        Leave(*record, instance, record->runs.Size());
    }

    running_ = false;
    return Result<void>::Success();
}

void GameFeatureMachine::CloseWorld(GameFeatureInstance& instance) noexcept {
    for (usize index = records_.Size(); index-- > 0;) {
        GameFeatureRecord& record = Record(index);
        // 도는 중인 기능은 아직(이제) 일부만 World를 가졌다.
        if (walk_.record == &record && walk_.instance == &instance) {
            RemoveWorld(record, instance, walk_.count);
        } else if (record.instances.Contains(&instance)) {
            RemoveWorld(record, instance, record.runs.Size());
        }
    }
}

void GameFeatureMachine::JoinPlayer(GameFeatureInstance& instance,
                                    ObjectHandle playerController) noexcept {
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        World* const world = instance.CurrentWorld();
        if (world != nullptr && record->instances.Contains(&instance)) {
            TellPlayer(*record, instance, *world, playerController);
        }
    }
}

void GameFeatureMachine::RegenerateActors(GameFeatureInstance& instance) noexcept {
    World* const world = instance.CurrentWorld();
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        for (const UniquePtr<GameFeatureActionRun>& run : record->runs) {
            // 앞 hook이 World를 없앴을 수 있다. 그러면 world를 읽지 않는다.
            if (world == nullptr || instance.CurrentWorld() != world) {
                return;
            }

            if (record->instances.Contains(&instance)) {
                run->OnActorsRegenerated(instance, *world);
            }
        }
    }
}

void GameFeatureMachine::RemoveInstance(GameFeatureInstance& instance) noexcept {
    for (usize index = records_.Size(); index-- > 0;) {
        GameFeatureRecord& record = Record(index);
        if (record.instances.Contains(&instance)) {
            Forget(record.instances, instance);
            RemoveWorld(record, instance, record.runs.Size());
            Leave(record, instance, record.runs.Size());
        }
    }

    Forget(instances_, instance);
}

Result<void> GameFeatureMachine::Join(GameFeatureRecord& record, GameFeatureInstance& instance,
                                      usize& failed) noexcept {
    for (usize at = 0; at < record.runs.Size(); ++at) {
        if (auto added = record.runs[at]->OnInstanceAdded(instance); !added) {
            Leave(record, instance, at);
            failed = at;
            return added;
        }
    }

    World* const world = instance.CurrentWorld();
    if (world == nullptr) {
        return record.instances.TryPushBack(&instance);
    }

    if (auto added = AddWorld(record, instance, failed); !added) {
        Leave(record, instance, record.runs.Size());
        return added;
    }

    // 지금 있는 플레이어만 적어 둔다. 아래 hook이 플레이어를 더하면 JoinPlayer가 모든 action에
    // 알린다.
    Array<ObjectHandle> players(allocator_);
    if (auto listed = CollectPlayers(instance, players); !listed) {
        RemoveWorld(record, instance, record.runs.Size());
        Leave(record, instance, record.runs.Size());
        failed = 0;
        return listed;
    }

    if (auto kept = record.instances.TryPushBack(&instance); !kept) {
        return kept;
    }

    for (usize index = 0; index < players.Size() && instance.CurrentWorld() == world; ++index) {
        TellPlayer(record, instance, *world, players[index]);
    }

    return Result<void>::Success();
}

Result<void> GameFeatureMachine::AddWorld(GameFeatureRecord& record, GameFeatureInstance& instance,
                                          usize& failed) noexcept {
    World* const world = instance.CurrentWorld();
    const WorldWalk outer = walk_;
    Result<void> added = Result<void>::Success();
    for (usize at = 0; at < record.runs.Size() && added; ++at) {
        walk_ = WorldWalk{&record, &instance, at};
        added = record.runs[at]->OnWorldAdded(instance, *world);
        // World를 없앤 action은 실패한 것과 같다. 앞의 action에서는 CloseWorld가 이미 뺐다.
        if (instance.CurrentWorld() != world) {
            added = Result<void>::Failure(added ? ErrorCode::Cancelled : added.Error());
        }

        if (!added) {
            failed = at;
        }
    }

    walk_ = outer;
    if (!added && instance.CurrentWorld() == world) {
        RemoveWorld(record, instance, failed);
    }

    return added;
}

Result<void> GameFeatureMachine::CollectPlayers(GameFeatureInstance& instance,
                                                Array<ObjectHandle>& out) const noexcept {
    World& world = *instance.CurrentWorld();
    const auto* const gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return Result<void>::Success();
    }

    for (const ObjectHandle controller : gameplay->Controllers()) {
        if (!IsPlayer(world, controller)) {
            continue;
        }

        if (auto listed = out.TryPushBack(controller); !listed) {
            return listed;
        }
    }

    return Result<void>::Success();
}

void GameFeatureMachine::RemoveWorld(GameFeatureRecord& record, GameFeatureInstance& instance,
                                     usize count) noexcept {
    World* const world = instance.CurrentWorld();
    const WorldWalk outer = walk_;
    // hook이 World를 없애면 남은 action에서는 CloseWorld가 뺐다.
    for (usize at = count; at > 0 && world != nullptr && instance.CurrentWorld() == world; --at) {
        walk_ = WorldWalk{&record, &instance, at - 1};
        record.runs[at - 1]->OnWorldRemoved(instance, *world);
    }

    walk_ = outer;
}

bool GameFeatureMachine::IsPlayer(World& world, ObjectHandle playerController) noexcept {
    // AI의 Controller와 아직 잇지 않은 PlayerController는 플레이어가 아니다.
    const auto joined =
        world.With<PlayerController>(playerController, [](const PlayerController& value) noexcept {
            return !value.PlayerHandle().IsNull();
        });
    return joined && joined.Value() && !world.IsDestroyRequested(playerController);
}

void GameFeatureMachine::TellPlayer(GameFeatureRecord& record, GameFeatureInstance& instance,
                                    World& world, ObjectHandle playerController) noexcept {
    for (const UniquePtr<GameFeatureActionRun>& run : record.runs) {
        // 앞 hook이 World를 없앴을 수 있다. 그러면 world를 읽지 않는다.
        if (instance.CurrentWorld() != &world || !IsPlayer(world, playerController)) {
            return;
        }

        run->OnPlayerJoined(instance, world, playerController);
    }
}

void GameFeatureMachine::Leave(GameFeatureRecord& record, GameFeatureInstance& instance,
                               usize count) noexcept {
    for (usize at = count; at-- > 0;) {
        record.runs[at]->OnInstanceRemoved(instance);
    }
}

void GameFeatureMachine::LeaveAll(GameFeatureRecord& record) noexcept {
    while (!record.instances.IsEmpty()) {
        GameFeatureInstance& instance = *record.instances.Last();
        (void)record.instances.TryPopBack();
        RemoveWorld(record, instance, record.runs.Size());
        Leave(record, instance, record.runs.Size());
    }
}

} // namespace rocks::detail
