#include "ActorExtensionState.h"

#include "ModularGameplayLog.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 수신 Actor의 등록, World 교체, 재생성이다(Docs/Design/ModularGameplay 3.2·3.4절).
namespace rocks::detail {

namespace {

// 사라진 수신 Actor를 버리기 시작하는 가장 작은 수이자, 빈 자리를 모아 없애기 시작하는 수다.
constexpr usize MinPruneCount = 64;

} // namespace

ActorExtensionState::ActorExtensionState(TypeRegistry& types, Allocator& allocator) noexcept
    : types_(types), allocator_(allocator), classes_(allocator), receivers_(allocator),
      groups_(allocator), lost_(allocator), pruneAt_(MinPruneCount) {
}

// --- World ---

Result<void> ActorExtensionState::OpenWorld(World& world) noexcept {
    if (world_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto listening = world.AddRegenerationHandleListener(&RemapHandles, this); !listening) {
        return listening;
    }

    world_ = &world;
    ++worldNumber_;
    return Result<void>::Success();
}

void ActorExtensionState::CloseWorld(World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    // World가 끝날 때 Actor마다 이미 수신을 그만두었다. 남은 것은 그만두기를 잊은 Actor와 시작하지
    // 않은 World의 Actor다. 파괴된 World에는 부를 것이 없다.
    PruneReceivers();
    if (world.State() != WorldState::Destroyed) {
        CloseReceivers();
        if (world_ != &world) {
            return;
        }
    }

    // World가 이미 파괴됐으면 지울 listener도 없다.
    (void)world.RemoveRegenerationHandleListener(&RemapHandles, this);
    world_ = nullptr;
    ++worldNumber_;
    receivers_.Clear();
    groups_.Clear();
    lost_.Clear();
    pruneAt_ = MinPruneCount;
    leakReported_ = false;
    unsettled_ = false;
}

void ActorExtensionState::CloseReceivers() noexcept {
    if (receivers_.Count() == 0) {
        return;
    }

    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(TypeId{}, receivers); !collected) {
        Log::Error(LogModularGameplay,
                   "{Count} actors of World {World} were not told that they stopped receiving: "
                   "{Error}",
                   receivers_.Count(), world_->Name(), ErrorCodeName(collected.Error()));
        return;
    }

    World& world = *world_;
    const uint64 number = worldNumber_;
    for (const ReceiverKey& key : receivers) {
        if (worldNumber_ != number) {
            return;
        }

        if (IsReceiving(key)) {
            (void)RemoveReceiver(world, key.actor);
        }
    }
}

void ActorExtensionState::Settle() noexcept {
    if (!unsettled_) {
        return;
    }

    unsettled_ = false;
    Array<LostReceiver> lost = Move(lost_);
    lost_ = Array<LostReceiver>(allocator_);
    Array<ReceiverKey> receivers(allocator_);
    for (auto [actor, receiver] : receivers_) {
        if (!receiver.unsettled) {
            continue;
        }

        if (!receivers.TryPushBack(ReceiverKey{actor, receiver.serial})) {
            // 이번에 닿지 못한 것은 다음 프레임에 한다.
            unsettled_ = true;
            break;
        }
    }

    const uint64 number = worldNumber_;
    for (const LostReceiver& item : lost) {
        if (worldNumber_ != number) {
            return;
        }

        Leave(item.key, item.chain, {});
    }

    algo::Sort(receivers.View(), [](const ReceiverKey& left, const ReceiverKey& right) noexcept {
        return left.serial < right.serial;
    });
    for (const ReceiverKey& key : receivers) {
        if (!IsReceiving(key)) {
            continue;
        }

        ExtensionReceiver& receiver = *receivers_.Find(key.actor);
        receiver.resumed = false;
        receiver.unsettled = false;
        const SharedPtr<ActorClassChain> chain = receiver.group->chain;
        DropReleasedComponents(key.actor);
        for (const TypeId receiverClass : chain->classes) {
            AttachRequests(key, receiverClass);
        }
    }
}

// --- 수신 Actor ---

Result<SharedPtr<ActorClassChain>>
ActorExtensionState::ReadClassChain(TypeId actorClass) const noexcept {
    using Output = Result<SharedPtr<ActorClassChain>>;
    auto made = SharedPtr<ActorClassChain>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    const TypeId root = ObjectTypeIdOf<Actor>();
    TypeId current = actorClass;
    while (current != TypeId{} && current != root) {
        auto lease = types_.Acquire(current);
        if (!lease) {
            return Output::Failure(lease.Error());
        }

        if (auto pushed = made.Value()->classes.TryPushBack(current); !pushed) {
            return Output::Failure(pushed.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return made;
}

Result<ActorClassGroup*> ActorExtensionState::FindOrAddGroup(TypeId actorClass) noexcept {
    using Output = Result<ActorClassGroup*>;
    if (const SharedPtr<ActorClassGroup>* known = groups_.Find(actorClass)) {
        return Output::Success(known->Get());
    }

    auto chain = ReadClassChain(actorClass);
    if (!chain) {
        return Output::Failure(chain.Error());
    }

    auto made = SharedPtr<ActorClassGroup>::TryMake(allocator_, allocator_);
    if (!made) {
        return Output::Failure(made.Error());
    }

    ActorClassGroup* const group = made.Value().Get();
    group->chain = Move(chain.Value());
    if (auto inserted = groups_.Insert(actorClass, Move(made.Value())); !inserted) {
        return Output::Failure(inserted.Error());
    }

    return Output::Success(group);
}

void ActorExtensionState::Vacate(const ExtensionReceiver& receiver) noexcept {
    receiver.group->receivers[receiver.index] = ReceiverKey{};
    ++receiver.group->vacant;
}

void ActorExtensionState::CompactGroup(ActorClassGroup& group) noexcept {
    if (group.vacant < MinPruneCount || group.vacant * 2 < group.receivers.Size()) {
        return;
    }

    usize kept = 0;
    for (const ReceiverKey& key : group.receivers) {
        if (key.serial != 0) {
            receivers_.Find(key.actor)->index = kept;
            group.receivers[kept++] = key;
        }
    }

    // 줄이기는 할당하지 않는다.
    (void)group.receivers.TryResize(kept);
    group.vacant = 0;
}

bool ActorExtensionState::IsReceiving(ObjectHandle actor,
                                      const ExtensionReceiver& receiver) const noexcept {
    return !receiver.ended && world_->HasActor(actor);
}

bool ActorExtensionState::IsReceiving(const ReceiverKey& key) const noexcept {
    const ExtensionReceiver* receiver = receivers_.Find(key.actor);
    return receiver != nullptr && receiver->serial == key.serial &&
           IsReceiving(key.actor, *receiver);
}

bool ActorExtensionState::IsReceiver(ObjectHandle actor) const noexcept {
    const ExtensionReceiver* receiver = receivers_.Find(actor);
    return receiver != nullptr && IsReceiving(actor, *receiver);
}

Result<void> ActorExtensionState::AddReceiver(World& world, ObjectHandle actor) noexcept {
    if (world_ != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto state = world.GetActorState(actor);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (ExtensionReceiver* known = receivers_.Find(actor)) {
        if (!known->resumed) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        // 재생성한 Actor는 같은 Actor다. 만든 컴포넌트를 이어받고 event를 다시 보내지 않는다.
        known->resumed = false;
        known->unsettled = false;
        const ReceiverKey key{actor, known->serial};
        const SharedPtr<ActorClassChain> chain = known->group->chain;
        DropReleasedComponents(actor);
        for (const TypeId receiverClass : chain->classes) {
            AttachRequests(key, receiverClass);
        }

        return Result<void>::Success();
    }

    TypeId actorClass;
    {
        ObjectAccessScope scope(world.Access());
        auto type = world.Objects().AcquireType(world.Access(), actor);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        actorClass = type.Value().Id();
    }

    if (receivers_.Count() >= pruneAt_) {
        PruneReceivers();
    }

    auto group = FindOrAddGroup(actorClass);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    const ReceiverKey key{actor, nextSerial_++};
    ExtensionReceiver receiver(allocator_);
    receiver.group = group.Value();
    receiver.index = group.Value()->receivers.Size();
    receiver.serial = key.serial;
    if (auto listed = group.Value()->receivers.TryPushBack(key); !listed) {
        return listed;
    }

    if (auto inserted = receivers_.Insert(actor, Move(receiver)); !inserted) {
        (void)group.Value()->receivers.TryPopBack();
        return Result<void>::Failure(inserted.Error());
    }

    // 이 뒤에 등록한 처리기는 이 Actor를 ExtensionHandlerAdded로 들었다.
    EventRun run(*this, RunKind::Arriving, key, group.Value()->chain, key.serial);
    for (; run.level < run.chain->classes.Size(); ++run.level) {
        run.told = 0;
        AttachRequests(key, run.chain->classes[run.level]);
        // 컴포넌트나 처리기가 수신을 그만두게 했으면 남은 단계는 없다.
        if (!IsReceiving(key)) {
            return Result<void>::Success();
        }

        Announce(run, ExtensionReceiverAdded.Id());
    }

    return Result<void>::Success();
}

Result<void> ActorExtensionState::RemoveReceiver(World& world, ObjectHandle actor) noexcept {
    if (world_ != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ExtensionReceiver* known = receivers_.Find(actor);
    if (known == nullptr || known->ended) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (world.IsEndedForRegeneration(actor)) {
        // 새 Actor와 그 컴포넌트가 곧 이 기록을 이어받는다(Remap).
        known->ended = true;
        return Result<void>::Success();
    }

    // 먼저 목록에서 뺀다. 처리기가 다시 부르거나 새 요청이 이 Actor를 만나지 않는다.
    const ReceiverKey key{actor, known->serial};
    ActorClassGroup& group = *known->group;
    const SharedPtr<ActorClassChain> chain = group.chain;
    const Array<CreatedComponent> created = Move(known->created);
    Vacate(*known);
    receivers_.Erase(actor);
    CompactGroup(group);
    Leave(key, chain, created.View());
    return Result<void>::Success();
}

void ActorExtensionState::Leave(const ReceiverKey& key, const SharedPtr<ActorClassChain>& chain,
                                Span<const CreatedComponent> created) noexcept {
    EventRun run(*this, RunKind::Leaving, key, chain, nextSerial_);
    for (; run.level < chain->classes.Size(); ++run.level) {
        // 처리기가 World를 닫았으면 컴포넌트도 처리기를 부를 곳도 없다.
        if (worldNumber_ != run.world) {
            return;
        }

        run.told = 0;
        for (const CreatedComponent& item : created) {
            if (item.receiverClass == chain->classes[run.level]) {
                DestroyCreated(key.actor, item.component);
            }
        }

        Announce(run, ExtensionReceiverRemoved.Id());
    }
}

void ActorExtensionState::PruneReceivers() noexcept {
    World& world = *world_;
    usize leaked = 0;
    // 재생성하는 도중의 옛 Actor는 곧 새 Actor로 옮겨진다.
    auto erased = receivers_.EraseIf(
        [&world, &leaked](const ObjectHandle& actor, const ExtensionReceiver& receiver) noexcept {
            if (world.HasActor(actor) || world.IsEndedForRegeneration(actor)) {
                return false;
            }

            leaked += receiver.ended ? 0 : 1;
            Vacate(receiver);
            return true;
        });
    (void)erased;
    for (auto [actorClass, group] : groups_) {
        CompactGroup(*group);
    }

    pruneAt_ = math::Max(MinPruneCount, receivers_.Count() * 2);
    if (leaked != 0 && !leakReported_) {
        leakReported_ = true;
        Log::Warning(LogModularGameplay,
                     "{Count} actors of World {World} are gone but never stopped receiving "
                     "extensions; call RemoveExtensionReceiver from OnDestroy, and before OnAwake "
                     "returns a failure",
                     leaked, world.Name());
    }
}

Result<void> ActorExtensionState::CollectReceivers(TypeId receiverClass,
                                                   Array<ReceiverKey>& out) const noexcept {
    bool sorted = true;
    uint64 last = 0;
    for (auto [actorClass, group] : groups_) {
        if (receiverClass != TypeId{} && !group->chain->classes.Contains(receiverClass)) {
            continue;
        }

        for (const ReceiverKey& key : group->receivers) {
            if (key.serial == 0) {
                continue;
            }

            if (auto pushed = out.TryPushBack(key); !pushed) {
                return pushed;
            }

            sorted = sorted && last < key.serial;
            last = key.serial;
        }
    }

    // 클래스가 하나면 이미 순서대로다.
    if (!sorted) {
        algo::Sort(out.View(), [](const ReceiverKey& left, const ReceiverKey& right) noexcept {
            return left.serial < right.serial;
        });
    }

    return Result<void>::Success();
}

// --- 재생성 ---

uint32 ActorExtensionState::RemapHandles(void* owner, ActorRegenerationRemap remap,
                                         void* user) noexcept {
    auto& state = *static_cast<ActorExtensionState*>(owner);
    return state.Remap(*state.world_, remap, user);
}

uint32 ActorExtensionState::Remap(World& world, ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    usize forgotten = 0;
    Array<ObjectHandle> moving(allocator_);
    for (auto [actor, receiver] : receivers_) {
        for (usize index = 0; index < receiver.created.Size();) {
            ObjectHandle& component = receiver.created[index].component;
            const uint32 moved = RemapRegenerationHandle(component, remap, user);
            changed += moved;
            // 새 revision에서 만들지 못한 컴포넌트는 잊는다. 이어받기나 Settle이 다시 만든다.
            if (moved == 0 && world.IsEndedForRegeneration(component)) {
                (void)receiver.created.TryRemoveAt(index);
                receiver.unsettled = true;
                unsettled_ = true;
                continue;
            }

            ++index;
        }

        ObjectHandle fresh = actor;
        if (RemapRegenerationHandle(fresh, remap, user) == 0 &&
            !world.IsEndedForRegeneration(actor)) {
            continue;
        }

        if (!moving.TryPushBack(actor)) {
            ++forgotten;
        }
    }

    RefreshClassChains();
    for (const ObjectHandle old : moving) {
        ExtensionReceiver receiver(Move(*receivers_.Find(old)));
        receivers_.Erase(old);
        ObjectHandle fresh = old;
        if (RemapRegenerationHandle(fresh, remap, user) == 0) {
            // 만들지 못한 Actor다. 이 안에서는 게임 코드를 부를 수 없어 알림을 미룬다.
            Vacate(receiver);
            unsettled_ = true;
            if (!lost_.TryPushBack(
                    LostReceiver{ReceiverKey{old, receiver.serial}, receiver.group->chain})) {
                ++forgotten;
            }

            continue;
        }

        // 옛 Actor가 RemoveReceiver를 부르지 않았어도 새 Actor가 이어받는다.
        receiver.ended = false;
        receiver.resumed = true;
        receiver.unsettled = true;
        unsettled_ = true;
        ActorClassGroup& group = *receiver.group;
        const usize index = receiver.index;
        group.receivers[index].actor = fresh;
        if (receivers_.Insert(fresh, Move(receiver))) {
            ++changed;
        } else {
            group.receivers[index] = ReceiverKey{};
            ++group.vacant;
            ++forgotten;
        }
    }

    if (forgotten != 0) {
        Log::Error(LogModularGameplay,
                   "{Count} regenerated actors of World {World} lost the record of the components "
                   "that were requested for them (out of memory)",
                   forgotten, world.Name());
    }

    return changed;
}

void ActorExtensionState::RefreshClassChains() noexcept {
    // 다시 읽은 클래스는 부모가 달라졌을 수 있다.
    for (auto [actorClass, group] : groups_) {
        auto chain = ReadClassChain(actorClass);
        if (chain) {
            group->chain = Move(chain.Value());
            continue;
        }

        Log::Error(LogModularGameplay,
                   "The base classes of actor class {Class} could not be read again: {Error}",
                   actorClass, ErrorCodeName(chain.Error()));
    }
}

} // namespace rocks::detail
