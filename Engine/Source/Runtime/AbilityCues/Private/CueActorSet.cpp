#include "CueActorSet.h"

#include "CueTime.h"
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

// 켜고 끄는 것이 마지막이다. OnEnable과 OnDisable이 제자리에 놓인 Actor를 본다.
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

// 새 Actor를 끈 채 깨우고 클래스가 정한 상태를 적는다. 자리를 잡은 뒤에 켜려는 것이다. 깨우는 동안
// FinishCue를 부를 수 있으므로 actor를 먼저 적는다. 실패해도 actor가 남아 있을 수 있다.
Result<void> SpawnCueActor(World& world, TypeId type, const SpawnParams& params,
                           ObjectHandle& actor, CueActorState& state) noexcept {
    const auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    actor = spawned.Value();
    bool startsEnabled = false;
    auto made = world.With<Actor>(spawned.Value(), [&](Actor& value) noexcept {
        startsEnabled = value.IsEnabled();
        return value.SetEnabled(false);
    });
    if (made) {
        made = world.FinishSpawning(spawned.Value());
    }

    if (!made) {
        return made;
    }

    return world.With<Actor>(spawned.Value(), [&](const Actor& value) noexcept {
        state = CueActorStateOf(value);
        state.enabled = state.enabled || startsEnabled;
    });
}

// 있던 자리에 두고 뗀다. 월드 값으로 나타낼 수 없으면 상대 값을 둔다.
Result<void> DetachCueActor(SceneComponent& root) noexcept {
    return root.Detach(AttachmentRule::KeepWorld) ? Result<void>::Success() : root.Detach();
}

ObjectHandle LiveInstigator(World& world, const QueuedAbilityCue& cue) noexcept {
    const ObjectHandle instigator = cue.parameters.instigator;
    return IsLiveCueObject(world, instigator) ? instigator : ObjectHandle{};
}

} // namespace

CueActorSet::CueActorSet(Allocator& allocator) noexcept
    : used_(allocator), spares_(allocator), goals_(allocator) {
}

// --- 신호 ---

bool CueActorSet::Deliver(World& world, usize asset, const CueActorSettings& settings,
                          const QueuedAbilityCue& cue) noexcept {
    const AbilityCueParameters& parameters = cue.parameters;
    for (usize index = 0; index < used_.Size(); ++index) {
        UsedActor& used = used_[index];
        const bool isSame =
            used.asset == asset && used.tag == cue.tag && used.component == cue.component &&
            used.target == cue.target &&
            (!settings.perInstigator || used.instigator == parameters.instigator) &&
            (!settings.perSourceObject || used.sourceObject == parameters.sourceObject);
        if (!isSame || used.ending || used.finished || !IsLiveCueObject(world, used.actor)) {
            continue;
        }

        used.instigator = parameters.instigator;
        used.sourceObject = parameters.sourceObject;
        (void)world.With<Actor>(used.actor, [&](Actor& actor) noexcept {
            return actor.SetInstigator(LiveInstigator(world, cue));
        });
        Call(world, index, settings, cue);
        return true;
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

    // 만들거나 켜는 동안 스스로 끝냈거나 없앴으면 다음 Sweep이 거둔다.
    if (!used_[index].finished && IsLiveCueObject(world, used_[index].actor)) {
        Call(world, index, settings, cue);
    }

    return Result<void>::Success();
}

// 모아 둔 Actor나 새 Actor를 used_[index]에 채우고 place에 놓은 뒤 켠다.
Result<void> CueActorSet::Obtain(World& world, usize index, const QueuedAbilityCue& cue,
                                 const CuePlace& place) noexcept {
    // 만드는 동안에는 used_가 옮겨지지 않는다.
    UsedActor& used = used_[index];
    SpareActor spare;
    if (TakeSpare(world, used.type, spare)) {
        used.actor = spare.actor;
        used.state = spare.state;
    } else {
        SpawnParams params = SpawnParams::At(place.transform);
        params.replacesRootTransform = true;
        if (auto made = SpawnCueActor(world, used.type, params, used.actor, used.state); !made) {
            return made;
        }
    }

    if (auto placed = PlaceCueActor(world, used.actor, place); !placed) {
        return placed;
    }

    return world.With<Actor>(used.actor, [&](Actor& actor) noexcept {
        auto owned = SetCueActorOwners(actor, cue.target, LiveInstigator(world, cue));
        return owned ? SetCueActorState(actor, used.state) : Result<void>::Failure(owned.Error());
    });
}

// 쓸 수 있는 것이 없으면 거짓이다. 모아 둔 동안 사라진 것은 버리고, 격리된 것은 없앤다.
bool CueActorSet::TakeSpare(World& world, TypeId type, SpareActor& out) noexcept {
    for (usize index = spares_.Size(); index > 0; --index) {
        const SpareActor spare = spares_[index - 1];
        if (spare.type != type) {
            continue;
        }

        (void)spares_.TryRemoveAt(index - 1);
        if (!IsLiveCueObject(world, spare.actor)) {
            continue;
        }

        if (!world.IsScriptObjectIsolated(spare.actor)) {
            out = spare;
            return true;
        }

        (void)world.DestroyActor(spare.actor);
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
            BeginEnding(world, used, CueSeconds(settings, settings.executedLifeMs));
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

void CueActorSet::Remove(World& world, const QueuedAbilityCue& cue) noexcept {
    const AbilityCueParameters nothing;
    for (UsedActor& used : used_) {
        if (!used.held || used.component != cue.component || used.tag != cue.tag ||
            !IsLiveCueObject(world, used.actor)) {
            continue;
        }

        used.held = false;
        BeginEnding(world, used, used.finishDelay);
        // 켜진 뒤 컴포넌트의 몸 Actor가 바뀌었을 수 있다. 연출이 붙은 것은 켤 때의 몸이다.
        const bool hasTarget = !cue.stopsOnly && IsLiveCueObject(world, used.target);
        const ObjectHandle target = hasTarget ? used.target : ObjectHandle{};
        (void)world.With<AbilityCueActor>(used.actor, [&](AbilityCueActor& actor) noexcept {
            actor.OnCueRemoved(target, hasTarget ? cue.parameters : nothing);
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

void CueActorSet::BeginEnding(World& world, UsedActor& used, double seconds) noexcept {
    used.ending = true;
    used.finishAt = world.Clock().GameTimeSeconds() + seconds;
    used.endingRevision = world.ScriptRevision();
}

bool CueActorSet::IsStuck(World& world, const UsedActor& used) noexcept {
    if (!used.ending || math::IsFinite(used.finishAt)) {
        return false;
    }

    if (world.IsScriptObjectIsolated(used.actor)) {
        return true;
    }

    // 다시 읽으면 FinishCue를 부르려고 기다리던 것이 취소된다. C++ 클래스는 그대로다.
    if (used.endingRevision == world.ScriptRevision()) {
        return false;
    }

    const auto type = world.Objects().Types().Acquire(used.type);
    return type && type.Value().Ops().externalInstance.lifecycle != nullptr;
}

void CueActorSet::Sweep(World& world) noexcept {
    const double now = world.Clock().GameTimeSeconds();
    usize index = 0;
    while (index < used_.Size()) {
        const UsedActor used = used_[index];
        const bool isLive = IsLiveCueObject(world, used.actor);
        const bool isLost =
            !IsLiveCueObject(world, used.component) || !IsLiveCueObject(world, used.target);
        if (isLive && !isLost && !used.finished && now < used.finishAt && !IsStuck(world, used)) {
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

    // 수명이 있는 것을 모으면 다시 쓰는 도중에 사라진다. 격리된 스크립트 Actor는 다시 써도 아무
    // 함수도 받지 않는다. OnRecycle은 그런 것에도 부른다.
    const auto keeps = world.With<AbilityCueActor>(used.actor, [](AbilityCueActor& actor) noexcept {
        return actor.OnRecycle() && actor.InitialLifeSpan() <= 0.0;
    });
    if (!keeps || !keeps.Value() || !Rest(world, used.actor) ||
        world.IsScriptObjectIsolated(used.actor) || !Store({used.actor, used.type, used.state})) {
        (void)world.DestroyActor(used.actor);
    }
}

// 쓰던 Actor를 끄고 뗀다. OnDisable은 아직 붙은 채 본다. 충돌을 먼저 꺼서 떼며 부딪치지 않는다.
// 끄는 동안 사라졌으면 실패다. 이미 꺼져 있던 것은 끄면서 취소되지 않으므로 기다리는 스크립트를
// 따로 취소한다.
bool CueActorSet::Rest(World& world, ObjectHandle actor) noexcept {
    const auto rested = world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        if (auto set = SetCueActorState(value, Resting); !set) {
            return set;
        }

        auto detached = world.With<SceneComponent>(value.RootComponent(), &DetachCueActor);
        return detached ? SetCueActorOwners(value, {}, {})
                        : Result<void>::Failure(detached.Error());
    });
    world.CancelPendingScriptCalls(actor);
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
    SpareActor spare{.type = type};
    auto made = SpawnCueActor(world, type, {}, spare.actor, spare.state);
    if (made) {
        made = world.With<Actor>(
            spare.actor, [](Actor& actor) noexcept { return SetCueActorState(actor, Resting); });
        world.CancelPendingScriptCalls(spare.actor);
    }

    if (made && !Store(spare)) {
        made = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!made && !spare.actor.IsNull()) {
        (void)world.DestroyActor(spare.actor);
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
