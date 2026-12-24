#include "CueActorSet.h"

#include "KeepCuePlace.h"
#include "LiveCueObject.h"
#include "QueuedAbilityCue.h"

#include <Abilities/AbilitiesLog.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/CueActorSettings.h>
#include <AbilityCues/CuePlace.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr double CueSecondsPerMillisecond = 0.001;

// 스스로 끝내는 Actor는 시간으로 끝나지 않는다.
double CueSeconds(const CueActorSettings& settings, float milliseconds) noexcept {
    return settings.finishesItself ? platform::PlatformMath::Infinity<double>()
                                   : milliseconds * CueSecondsPerMillisecond;
}

// actor의 뿌리를 place에 놓고 붙인다. 전에 쓰며 남은 부착과 절대 설정은 버린다.
Result<void> PlaceCueActor(World& world, ObjectHandle actor, const CuePlace& place) noexcept {
    const auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    return world.With<SceneComponent>(
        root.Value(), [&](SceneComponent& scene) noexcept -> Result<void> {
            if (auto detached = scene.Detach(); !detached) {
                return detached;
            }

            if (auto relative = scene.SetAbsolute(false, false, false); !relative) {
                return relative;
            }

            auto placed = scene.SetRelativeTransform(place.transform);
            if (!placed || place.parent.IsNull()) {
                return placed;
            }

            if (auto attached = scene.AttachTo(place.parent, AttachmentRules::KeepWorldTransform(),
                                               place.socket);
                !attached) {
                return attached;
            }

            return KeepCuePlace(scene, place);
        });
}

CueActorState CueActorStateOf(const Actor& actor) noexcept {
    return {actor.IsEnabled(), actor.IsHidden(), actor.GetActorEnableCollision()};
}

// 켜는 것이 마지막이고 끄는 것도 숨긴 뒤다. OnEnable과 OnDisable이 다 놓인 Actor를 본다.
Result<void> SetCueActorState(Actor& actor, const CueActorState& state) noexcept {
    if (auto set = actor.SetActorEnableCollision(state.collides); !set) {
        return set;
    }

    if (auto set = actor.SetActorHiddenInGame(state.hidden); !set) {
        return set;
    }

    return actor.SetEnabled(state.enabled);
}

Result<void> SetCueActorOwners(Actor& actor, ObjectHandle owner, ObjectHandle instigator) noexcept {
    auto set = actor.SetOwner(owner);
    return set ? actor.SetInstigator(instigator) : Result<void>::Failure(set.Error());
}

// 모아 둔 동안의 상태다.
constexpr CueActorState Resting{.enabled = false, .hidden = true, .collides = false};

} // namespace

CueActorSet::CueActorSet(Allocator& allocator) noexcept
    : used_(allocator), spares_(allocator), goals_(allocator) {
}

// --- 신호 ---

bool CueActorSet::Deliver(World& world, usize asset, const CueActorSettings& settings,
                          const QueuedAbilityCue& cue) noexcept {
    const AbilityCueParameters& parameters = cue.parameters;
    for (usize index = 0; index < used_.Size(); ++index) {
        const UsedActor& used = used_[index];
        const bool isSame =
            used.asset == asset && used.tag == cue.tag && used.component == cue.component &&
            used.target == cue.target &&
            (!settings.perInstigator || used.instigator == parameters.instigator) &&
            (!settings.perSourceObject || used.sourceObject == parameters.sourceObject);
        if (isSame && !used.ending && !used.finished && IsLiveCueObject(world, used.actor)) {
            Call(world, index, settings, cue);
            return true;
        }
    }

    return false;
}

Result<void> CueActorSet::Make(World& world, usize asset, const CueActorSettings& settings,
                               const QueuedAbilityCue& cue, const CuePlace& place) noexcept {
    // 만드는 동안 FinishCue를 부를 수 있으므로 먼저 적는다.
    auto added = used_.TryEnsureCapacity(used_.Size() + 1);
    if (added) {
        added =
            used_.TryPushBack(UsedActor{.type = settings.type.Id(),
                                        .asset = asset,
                                        .component = cue.component,
                                        .target = cue.target,
                                        .tag = cue.tag,
                                        .instigator = cue.parameters.instigator,
                                        .sourceObject = cue.parameters.sourceObject,
                                        .finishDelay = CueSeconds(settings, settings.finishDelayMs),
                                        .finishAt = platform::PlatformMath::Infinity<double>()});
    }

    if (!added) {
        return added;
    }

    // 내는 동안에는 늘거나 줄지 않는다.
    const usize index = used_.Size() - 1;
    if (auto obtained = Obtain(world, index, cue, place); !obtained) {
        const ObjectHandle actor = used_[index].actor;
        (void)used_.TryRemoveAt(index);
        if (!actor.IsNull()) {
            (void)world.DestroyActor(actor);
        }

        return obtained;
    }

    if (!used_[index].finished) {
        Call(world, index, settings, cue);
    }

    return Result<void>::Success();
}

// 모아 둔 Actor나 새 Actor를 used_[index]에 채우고 place에 놓는다.
Result<void> CueActorSet::Obtain(World& world, usize index, const QueuedAbilityCue& cue,
                                 const CuePlace& place) noexcept {
    const ObjectHandle instigator = IsLiveCueObject(world, cue.parameters.instigator)
                                        ? cue.parameters.instigator
                                        : ObjectHandle{};
    SpareActor spare;
    if (TakeSpare(world, used_[index].type, spare)) {
        used_[index].actor = spare.actor;
        used_[index].state = spare.state;
        auto ready = PlaceCueActor(world, spare.actor, place);
        if (!ready) {
            return ready;
        }

        return world.With<Actor>(spare.actor, [&](Actor& actor) noexcept -> Result<void> {
            auto owned = SetCueActorOwners(actor, cue.target, instigator);
            return owned ? SetCueActorState(actor, spare.state)
                         : Result<void>::Failure(owned.Error());
        });
    }

    SpawnParams params = SpawnParams::At(place.transform);
    params.replacesRootTransform = true;
    params.owner = cue.target;
    params.instigator = instigator;
    const auto spawned = world.SpawnActorDeferred(used_[index].type, params);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    used_[index].actor = spawned.Value();
    (void)world.With<Actor>(spawned.Value(), [&](const Actor& actor) noexcept {
        used_[index].state = CueActorStateOf(actor);
    });
    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return finished;
    }

    return PlaceCueActor(world, spawned.Value(), place);
}

// 쓸 수 있는 것이 없으면 거짓이다. 모아 둔 동안 사라진 것은 버린다.
bool CueActorSet::TakeSpare(World& world, TypeId type, SpareActor& out) noexcept {
    for (usize index = spares_.Size(); index > 0; --index) {
        const SpareActor spare = spares_[index - 1];
        if (spare.type != type) {
            continue;
        }

        (void)spares_.TryRemoveAt(index - 1);
        if (IsLiveCueObject(world, spare.actor)) {
            out = spare;
            return true;
        }
    }

    return false;
}

void CueActorSet::Call(World& world, usize index, const CueActorSettings& settings,
                       const QueuedAbilityCue& cue) noexcept {
    // 부르는 동안에는 used_가 옮겨지지 않는다.
    UsedActor& used = used_[index];
    const bool isStarted = cue.event == AbilityCueEvent::Started;
    if (cue.event == AbilityCueEvent::Executed) {
        if (!used.held) {
            used.ending = true;
            used.finishAt =
                world.Clock().GameTimeSeconds() + CueSeconds(settings, settings.executedLifeMs);
        }
    } else {
        bool& took = isStarted ? used.tookStarted : used.tookActive;
        if (took && !(isStarted ? settings.repeatsStarted : settings.repeatsActive)) {
            return;
        }

        took = true;
        used.held = true;
    }

    (void)world.With<AbilityCueActor>(used.actor, [&](AbilityCueActor& actor) noexcept {
        if (isStarted) {
            actor.OnCueStarted(cue.target, cue.parameters);
        } else if (cue.event == AbilityCueEvent::Active) {
            actor.OnCueActive(cue.target, cue.parameters);
        } else {
            actor.OnCueExecuted(cue.target, cue.parameters);
        }
    });
}

void CueActorSet::Remove(World& world, const QueuedAbilityCue& cue, ObjectHandle target) noexcept {
    const AbilityCueParameters nothing;
    for (UsedActor& used : used_) {
        if (!used.held || used.component != cue.component || used.tag != cue.tag ||
            !IsLiveCueObject(world, used.actor)) {
            continue;
        }

        used.held = false;
        used.ending = true;
        used.finishAt = world.Clock().GameTimeSeconds() + used.finishDelay;
        (void)world.With<AbilityCueActor>(used.actor, [&](AbilityCueActor& actor) noexcept {
            actor.OnCueRemoved(target, target.IsNull() ? nothing : cue.parameters);
        });
    }
}

// --- 끝내기 ---

void CueActorSet::Lose(ObjectHandle component, tags::TagId tag) noexcept {
    for (UsedActor& used : used_) {
        used.finished =
            used.finished || (used.held && used.component == component && used.tag == tag);
    }
}

void CueActorSet::RequestFinish(ObjectHandle actor) noexcept {
    for (UsedActor& used : used_) {
        used.finished = used.finished || used.actor == actor;
    }
}

void CueActorSet::Sweep(World& world) noexcept {
    const double now = world.Clock().GameTimeSeconds();
    usize index = 0;
    while (index < used_.Size()) {
        const UsedActor used = used_[index];
        const bool isLive = IsLiveCueObject(world, used.actor);
        const bool isLost =
            !IsLiveCueObject(world, used.component) || !IsLiveCueObject(world, used.target);
        if (isLive && !isLost && !used.finished && now < used.finishAt) {
            ++index;
            continue;
        }

        (void)used_.TryRemoveAt(index);
        if (isLive && used.held) {
            (void)world.With<AbilityCueActor>(
                used.actor, [](AbilityCueActor& actor) noexcept { actor.OnCueRemoved({}, {}); });
        }

        Recycle(world, used);
    }
}

// 모아 둔다. 모을 수 없으면 없앤다.
void CueActorSet::Recycle(World& world, const UsedActor& used) noexcept {
    if (!IsLiveCueObject(world, used.actor)) {
        return;
    }

    // 수명이 있는 것을 모으면 다시 쓰는 도중에 사라진다.
    const auto keeps = world.With<AbilityCueActor>(used.actor, [](AbilityCueActor& actor) noexcept {
        return actor.InitialLifeSpan() <= 0.0 && actor.OnRecycle();
    });
    if (!keeps || !keeps.Value() || !Rest(world, used.actor) ||
        !Store({used.actor, used.type, used.state})) {
        (void)world.DestroyActor(used.actor);
    }
}

// 쓰던 Actor를 떼고 끈다. 끄는 동안 사라졌으면 실패다.
bool CueActorSet::Rest(World& world, ObjectHandle actor) noexcept {
    const auto rested = world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        auto detached = world.With<SceneComponent>(
            value.RootComponent(), [](SceneComponent& scene) noexcept { return scene.Detach(); });
        if (!detached) {
            return detached;
        }

        auto owned = SetCueActorOwners(value, {}, {});
        return owned ? SetCueActorState(value, Resting) : Result<void>::Failure(owned.Error());
    });
    return rested && IsLiveCueObject(world, actor);
}

bool CueActorSet::Store(const SpareActor& spare) noexcept {
    return spares_.TryEnsureCapacity(spares_.Size() + 1) && spares_.TryPushBack(spare);
}

// --- 미리 만들기 ---

Result<void> CueActorSet::Preallocate(TypeId type, uint32 count) noexcept {
    for (SpareGoal& goal : goals_) {
        if (goal.type == type) {
            goal.count = math::Max(goal.count, count);
            return Result<void>::Success();
        }
    }

    return goals_.TryPushBack(SpareGoal{type, count});
}

usize CueActorSet::CountOf(TypeId type) const noexcept {
    usize count = 0;
    for (const UsedActor& used : used_) {
        count += used.type == type ? 1 : 0;
    }

    for (const SpareActor& spare : spares_) {
        count += spare.type == type ? 1 : 0;
    }

    return count;
}

void CueActorSet::MakeSpare(World& world) noexcept {
    while (!goals_.IsEmpty() && CountOf(goals_.Last().type) >= goals_.Last().count) {
        (void)goals_.TryPopBack();
    }

    if (goals_.IsEmpty()) {
        return;
    }

    const TypeId type = goals_.Last().type;
    if (auto made = SpawnSpare(world, type); !made) {
        // 프레임마다 다시 실패하지 않게 그만둔다. 쓸 때 만든다.
        Log::Error(LogAbilities,
                   "Ability cue actors of type {Type} could not be made ahead: {Error}", type,
                   ErrorCodeName(made.Error()));
        (void)goals_.TryPopBack();
    }
}

Result<void> CueActorSet::SpawnSpare(World& world, TypeId type) noexcept {
    const auto spawned = world.SpawnActorDeferred(type);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    const ObjectHandle actor = spawned.Value();
    CueActorState state;
    auto made = world.With<Actor>(actor, [&](Actor& value) noexcept {
        state = CueActorStateOf(value);
        return SetCueActorState(value, Resting);
    });
    if (made) {
        made = world.FinishSpawning(actor);
    }

    if (made && !Store({actor, type, state})) {
        made = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!made) {
        (void)world.DestroyActor(actor);
    }

    return made;
}

// --- 수명 ---

uint32 CueActorSet::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (UsedActor& used : used_) {
        for (ObjectHandle* const handle :
             {&used.actor, &used.component, &used.target, &used.instigator, &used.sourceObject}) {
            changed += RemapRegenerationHandle(*handle, remap, user);
        }
    }

    for (SpareActor& spare : spares_) {
        changed += RemapRegenerationHandle(spare.actor, remap, user);
    }

    return changed;
}

void CueActorSet::Clear() noexcept {
    used_.Clear();
    spares_.Clear();
    goals_.Clear();
}

} // namespace rocks::detail
