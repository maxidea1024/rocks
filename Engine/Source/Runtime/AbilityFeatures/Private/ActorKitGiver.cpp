#include "AbilityFeaturesLog.h"
#include "ActorKitGiver.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/FindAbilitySystem.h>
#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 받은 쪽이 먼저 사라졌거나 게임이 먼저 뺐다. 거둘 것이 없다.
bool IsAlreadyGone(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::NotReady ||
           error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

} // namespace

Result<void> ActorKitGiver::Open() noexcept {
    if (auto listening = world_.AddRegenerationHandleListener(&RemapHandles, this); !listening) {
        return listening;
    }

    isListening_ = true;
    ReadKits();
    // 처리기는 handler_를 놓으면 다시 불리지 않으므로 this를 쥐어도 된다.
    auto handler = ExtensionHandler::TryCreate(
        allocator_, [this](World&, ObjectHandle actor, tags::TagId event) noexcept {
            OnActorEvent(actor, event);
        });
    if (!handler) {
        Close();
        return Result<void>::Failure(handler.Error());
    }

    // GameFeatureInstance의 필수 의존이라 언제나 있다. 이미 있는 Actor마다 이 안에서 처리기를
    // 부른다.
    auto added = instance_.GetSubsystem<ActorExtensionSubsystem>()->AddExtensionHandler(
        entry_.actorClass.Id(), Move(handler.Value()));
    if (added && IsOpen()) {
        handler_ = Move(added.Value());
        return Result<void>::Success();
    }

    const ErrorCode error = added ? ErrorCode::Cancelled : added.Error();
    if (!added) {
        Log::Error(LogAbilityFeatures, "{Feature}: ability entry {Entry} cannot be used ({Error})",
                   feature_, index_, ErrorCodeName(error));
    }

    Close();
    return Result<void>::Failure(error);
}

void ActorKitGiver::Close() noexcept {
    if (isClosed_) {
        return;
    }

    const SharedPtr<ActorKitGiver> hold = SharedFromThis();
    // 수신 중인 Actor마다 처리기가 거둔다.
    handler_.Reset();
    // 수신을 그만두는 것을 잊고 사라진 Actor의 것이다. 받은 컴포넌트는 남아 있을 수 있다.
    while (!grants_.IsEmpty()) {
        Take((*grants_.begin()).key);
    }

    RemoveOwed();
    if (isClosed_) {
        return;
    }

    isClosed_ = true;
    if (!owed_.IsEmpty() && HasWorld()) {
        Log::Error(LogAbilityFeatures,
                   "{Feature}: ability entry {Entry}: {Count} kits stay on actors whose ability "
                   "systems are busy",
                   feature_, index_, owed_.Size());
    }

    owed_.Clear();
    leases_.Clear();
    // 게임 코드가 World를 없앴으면 읽지 않는다.
    if (isListening_ && instance_.CurrentWorld() == &world_) {
        (void)world_.RemoveRegenerationHandleListener(&RemapHandles, this);
    }
}

bool ActorKitGiver::HasWorld() const noexcept {
    return instance_.CurrentWorld() == &world_ && world_.State() != WorldState::Destroyed;
}

void ActorKitGiver::ReadKits() noexcept {
    auto* const abilities = world_.GetSubsystem<AbilityWorldSubsystem>();
    for (const SoftObjectRef<AbilityKit>& kit : entry_.kits) {
        auto lease = abilities->Preload(kit);
        Result<void> kept =
            lease ? leases_.TryPushBack(Move(lease.Value())) : Result<void>::Failure(lease.Error());
        // 줄 때 다시 읽는다. 그때도 안 되면 그 까닭을 Actor마다 남긴다.
        if (!kept) {
            Log::Warning(LogAbilityFeatures,
                         "{Feature}: ability entry {Entry} could not read the kit {Kit} ahead "
                         "({Error})",
                         feature_, index_, kit.asset, ErrorCodeName(kept.Error()));
        }
    }
}

void ActorKitGiver::OnActorEvent(ObjectHandle actor, tags::TagId event) noexcept {
    // 게임 코드가 이 객체를 놓을 수 있다.
    const SharedPtr<ActorKitGiver> hold = SharedFromThis();
    if (event == ExtensionReceiverRemoved.Id() || event == ExtensionHandlerRemoved.Id()) {
        Take(actor);
        return;
    }

    const bool isReady = event == ExtensionActorReady.Id();
    if (isReady || event == ExtensionReceiverAdded.Id() || event == ExtensionHandlerAdded.Id()) {
        Give(actor, isReady);
        // 새 Actor가 이어 가질 것을 거두지 않게 나중에 버린다.
        PruneGrants();
    }
}

void ActorKitGiver::Give(ObjectHandle actor, bool isReady) noexcept {
    if (!IsOpen()) {
        return;
    }

    const ObjectHandle component = FindAbilitySystem(world_, actor);
    const ActorKitGrant* const known = grants_.Find(actor);
    if (known != nullptr && !known->isLost && known->component == component) {
        return;
    }

    if (component.IsNull()) {
        if (known != nullptr) {
            return;
        }

        if (isReady) {
            Log::Warning(LogAbilityFeatures,
                         "{Feature}: ability entry {Entry}: Actor #{Actor} is ready but has no "
                         "ability system, so it receives no abilities",
                         feature_, index_, actor.slot);
        } else {
            Log::Debug(LogAbilityFeatures,
                       "{Feature}: ability entry {Entry}: Actor #{Actor} has no ability system "
                       "yet; its abilities wait for ActorExtension.ActorReady",
                       feature_, index_, actor.slot);
        }

        return;
    }

    if (known != nullptr) {
        Take(actor);
        // 거두는 동안 게임 코드가 Actor를 내보냈거나 먼저 주었을 수 있다.
        if (!IsOpen() || grants_.Contains(actor) ||
            !instance_.GetSubsystem<ActorExtensionSubsystem>()->IsReceiver(actor)) {
            return;
        }
    }

    ActorKitGrant grant(allocator_);
    grant.serial = ++lastSerial_;
    grant.component = component;
    // 주고 나서 적지 못하는 일이 없게 자리를 먼저 잡는다.
    Result<void> kept = grant.kits.TryReserve(entry_.kits.Size());
    if (kept) {
        auto inserted = grants_.Insert(actor, Move(grant));
        kept = inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    if (!kept) {
        Log::Error(LogAbilityFeatures,
                   "{Feature}: ability entry {Entry}: Actor #{Actor} receives no abilities "
                   "({Error})",
                   feature_, index_, actor.slot, ErrorCodeName(kept.Error()));
        return;
    }

    const uint64 serial = lastSerial_;
    TakeOver(actor, *grants_.Find(actor));
    TakeFromOthers(actor, serial);
    if (!IsOpen()) {
        return;
    }

    GiveKits(actor, serial);
}

bool ActorKitGiver::HasLeft(ObjectHandle actor, ObjectHandle component) const noexcept {
    return !world_.HasActor(actor) || world_.IsPendingDestroy(actor) ||
           !(FindAbilitySystem(world_, actor) == component);
}

void ActorKitGiver::TakeOver(ObjectHandle actor, ActorKitGrant& record) noexcept {
    const ObjectHandle other = FindLeft(actor, record.component);
    if (other.IsNull()) {
        return;
    }

    ActorKitGrant& grant = *grants_.Find(other);
    record.kits = Move(grant.kits);
    record.nextKit = grant.nextKit;
    (void)grants_.Erase(other);
}

void ActorKitGiver::TakeFromOthers(ObjectHandle actor, uint64 serial) noexcept {
    while (IsOpen()) {
        const ActorKitGrant* const record = FindGrant(actor, serial);
        const ObjectHandle other =
            record != nullptr ? FindLeft(actor, record->component) : ObjectHandle{};
        if (other.IsNull()) {
            return;
        }

        Take(other);
    }
}

ObjectHandle ActorKitGiver::FindLeft(ObjectHandle actor, ObjectHandle component) noexcept {
    for (auto [other, grant] : grants_) {
        if (!(other == actor) && !grant.isLost && grant.component == component &&
            HasLeft(other, component)) {
            return other;
        }
    }

    return {};
}

void ActorKitGiver::GiveKits(ObjectHandle actor, uint64 serial) noexcept {
    for (;;) {
        const ActorKitGrant* const known = FindGrant(actor, serial);
        if (known == nullptr || known->nextKit >= entry_.kits.Size()) {
            return;
        }

        const ObjectHandle component = known->component;
        const SoftObjectRef<AbilityKit>& kit = entry_.kits[known->nextKit];
        // 불러온 게임에서는 기능이 다시 주므로 저장하지 않는다.
        const auto given = world_.With<AbilitySystemComponent>(
            component, [&kit](AbilitySystemComponent& abilities) noexcept {
                // Actor의 OnAwake가 붙인 컴포넌트는 그 hook이 끝난 뒤에 등록된다.
                return abilities.GetState() == ComponentState::Constructed &&
                               !abilities.IsRegistered()
                           ? Result<AbilityKitHandle>::Failure(ErrorCode::Busy)
                           : abilities.GiveKit(kit, {.savable = false});
            });
        if (!HasWorld()) {
            return;
        }

        ActorKitGrant* const grant = FindGrant(actor, serial);
        if (grant == nullptr) {
            // 받는 가운데 떠났거나 기능이 꺼졌다. 그때 거둔 것에는 이 kit이 없다.
            if (given) {
                RemoveKit(actor, given.Value());
            }

            return;
        }

        if (!given && given.Error() == ErrorCode::Busy) {
            hasPending_ = true;
            return;
        }

        // 주지 못한 것은 다시 하지 않는다.
        ++grant->nextKit;
        if (given) {
            // 자리는 Give가 잡았다.
            (void)grant->kits.TryPushBack(given.Value());
            continue;
        }

        Log::Error(LogAbilityFeatures,
                   "{Feature}: ability entry {Entry}: Actor #{Actor} could not receive the kit "
                   "{Kit} ({Error})",
                   feature_, index_, actor.slot, kit.asset, ErrorCodeName(given.Error()));
    }
}

void ActorKitGiver::Take(ObjectHandle actor) noexcept {
    ActorKitGrant* const known = grants_.Find(actor);
    if (known == nullptr) {
        return;
    }

    const Array<AbilityKitHandle> kits = Move(known->kits);
    (void)grants_.Erase(actor);
    for (usize left = kits.Size(); left != 0 && HasWorld(); --left) {
        RemoveKit(actor, kits[left - 1]);
    }
}

void ActorKitGiver::RemoveKit(ObjectHandle actor, const AbilityKitHandle& kit) noexcept {
    const auto removed = world_.With<AbilitySystemComponent>(
        kit.Component(),
        [&kit](AbilitySystemComponent& abilities) noexcept { return abilities.RemoveKit(kit); });
    if (removed || IsAlreadyGone(removed.Error())) {
        return;
    }

    ErrorCode error = removed.Error();
    if (error == ErrorCode::Busy && !isClosed_) {
        const auto owed = owed_.TryPushBack(OwedKit{actor, kit});
        if (owed) {
            hasPending_ = true;
            return;
        }

        error = owed.Error();
    }

    Log::Error(LogAbilityFeatures,
               "{Feature}: ability entry {Entry}: a kit of Actor #{Actor} could not be taken "
               "back ({Error})",
               feature_, index_, actor.slot, ErrorCodeName(error));
}

void ActorKitGiver::RemoveOwed() noexcept {
    const Array<OwedKit> owed = Move(owed_);
    for (const OwedKit& item : owed) {
        if (!HasWorld()) {
            return;
        }

        RemoveKit(item.actor, item.kit);
    }
}

ActorKitGrant* ActorKitGiver::FindGrant(ObjectHandle actor, uint64 serial) noexcept {
    ActorKitGrant* const grant = grants_.Find(actor);
    return grant != nullptr && grant->serial == serial ? grant : nullptr;
}

void ActorKitGiver::PruneGrants() noexcept {
    if (grants_.Count() < pruneAt_) {
        return;
    }

    Array<ObjectHandle> gone(allocator_);
    for (auto [actor, grant] : grants_) {
        if (!world_.HasActor(actor) && !gone.TryPushBack(actor)) {
            // 나머지는 다음에 버린다.
            break;
        }
    }

    // 받은 컴포넌트가 다른 Actor의 것이면 남아 있다.
    for (const ObjectHandle actor : gone) {
        Take(actor);
    }

    pruneAt_ = math::Max(MinPruneCount, grants_.Count() * 2);
}

// --- 스크립트 다시 읽기 ---

uint32 ActorKitGiver::RemapHandles(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
    return static_cast<ActorKitGiver*>(owner)->Remap(remap, user);
}

uint32 ActorKitGiver::Remap(ActorRegenerationRemap remap, void* user) noexcept {
    struct Moving {
        ObjectHandle from;
        ObjectHandle to;
    };

    uint32 changed = 0;
    usize forgotten = 0;
    Array<Moving> moving(allocator_);
    for (auto [actor, grant] : grants_) {
        const uint32 moved = RemapRegenerationHandle(grant.component, remap, user);
        changed += moved;
        if (moved != 0 || world_.IsEndedForRegeneration(grant.component)) {
            grant.kits.Clear();
            grant.isLost = true;
            hasPending_ = true;
        }

        // 새로 만들지 못한 Actor는 옛 handle로 떠난다.
        ObjectHandle fresh = actor;
        if (RemapRegenerationHandle(fresh, remap, user) != 0 &&
            !moving.TryPushBack(Moving{actor, fresh})) {
            ++forgotten;
        }
    }

    for (const Moving& move : moving) {
        ActorKitGrant grant = Move(*grants_.Find(move.from));
        (void)grants_.Erase(move.from);
        if (grants_.Insert(move.to, Move(grant))) {
            ++changed;
        } else {
            ++forgotten;
        }
    }

    if (forgotten != 0) {
        Log::Error(LogAbilityFeatures,
                   "{Feature}: ability entry {Entry}: {Count} regenerated actors lost the record "
                   "of the kits they received (out of memory)",
                   feature_, index_, forgotten);
    }

    return changed;
}

// --- 이어서 하기 ---

void ActorKitGiver::Continue() noexcept {
    if (!hasPending_ || !IsOpen()) {
        return;
    }

    const SharedPtr<ActorKitGiver> hold = SharedFromThis();
    hasPending_ = false;
    RemoveOwed();
    if (IsOpen()) {
        GiveRemaining();
    }
}

void ActorKitGiver::GiveRemaining() noexcept {
    struct Remaining {
        ObjectHandle actor;
        uint64 serial = 0;
    };

    Array<Remaining> remaining(allocator_);
    for (auto [actor, grant] : grants_) {
        const bool isWaiting = grant.isLost || grant.nextKit < entry_.kits.Size();
        if (isWaiting && !remaining.TryPushBack(Remaining{actor, grant.serial})) {
            // 이번에 닿지 못한 것은 다음 프레임에 한다.
            hasPending_ = true;
            break;
        }
    }

    algo::Sort(remaining.View(), [](const Remaining& left, const Remaining& right) noexcept {
        return left.serial < right.serial;
    });
    for (const Remaining& item : remaining) {
        if (!IsOpen()) {
            return;
        }

        const ActorKitGrant* const grant = FindGrant(item.actor, item.serial);
        if (grant == nullptr) {
            continue;
        }

        if (grant->isLost) {
            Give(item.actor, true);
        } else {
            GiveKits(item.actor, item.serial);
        }
    }
}

} // namespace rocks::detail
