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
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 사라진 수신 Actor를 버리기 시작하는 가장 작은 수다.
constexpr usize MinPruneCount = 64;

// 이미 사라졌다는 오류인지다.
bool IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

bool IsPendingDestroy(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return !state || state.Value() == ActorState::PendingDestroy;
}

} // namespace

ActorExtensionState::ActorExtensionState(TypeRegistry& types, Allocator& allocator) noexcept
    : types_(types), allocator_(allocator), classes_(allocator), receivers_(allocator),
      pruneAt_(MinPruneCount) {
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
    return Result<void>::Success();
}

void ActorExtensionState::CloseWorld(World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    // World가 이미 파괴됐으면 지울 listener도 없다.
    (void)world.RemoveRegenerationHandleListener(&RemapHandles, this);
    world_ = nullptr;
    receivers_.Clear();
    pruneAt_ = MinPruneCount;
    leakReported_ = false;
}

// --- 수신 Actor ---

Result<void> ActorExtensionState::ReadClassChain(TypeId actorClass,
                                                 Array<TypeId>& out) const noexcept {
    const TypeId root = ObjectTypeIdOf<Actor>();
    TypeId current = actorClass;
    while (current != TypeId{} && current != root) {
        auto lease = types_.Acquire(current);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto pushed = out.TryPushBack(current); !pushed) {
            return pushed;
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<void>::Success();
}

bool ActorExtensionState::IsReceiving(const ReceiverKey& key) const noexcept {
    const ExtensionReceiver* receiver = receivers_.Find(key.actor);
    return receiver != nullptr && receiver->serial == key.serial && !receiver->regenerating;
}

bool ActorExtensionState::IsReceiver(ObjectHandle actor) const noexcept {
    const ExtensionReceiver* receiver = receivers_.Find(actor);
    return receiver != nullptr && !receiver->regenerating;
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

    ExtensionReceiver* known = receivers_.Find(actor);
    if (known != nullptr && !known->regenerating) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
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

    Array<TypeId> chain(allocator_);
    if (auto read = ReadClassChain(actorClass, chain); !read) {
        return read;
    }

    ReceiverKey key{actor, 0};
    const bool resumed = known != nullptr;
    if (resumed) {
        // 재생성한 Actor는 같은 Actor다. 만든 컴포넌트를 이어받고 event를 다시 보내지 않는다.
        known->regenerating = false;
        known->actorClass = actorClass;
        key.serial = known->serial;
    } else {
        if (receivers_.Count() >= pruneAt_) {
            PruneReceivers();
        }

        ExtensionReceiver receiver(allocator_);
        receiver.actorClass = actorClass;
        receiver.serial = nextSerial_++;
        key.serial = receiver.serial;
        if (auto inserted = receivers_.Insert(actor, Move(receiver)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    if (resumed) {
        DropReleasedComponents(actor);
    }

    for (const TypeId receiverClass : chain) {
        AttachRequests(key, receiverClass);
        // 컴포넌트나 처리기가 수신을 그만두게 했으면 남은 단계는 없다.
        if (!IsReceiving(key)) {
            return Result<void>::Success();
        }

        if (resumed) {
            continue;
        }

        Announce(receiverClass, actor, ExtensionReceiverAdded.Id(), &key);
    }

    return Result<void>::Success();
}

Result<void> ActorExtensionState::RemoveReceiver(World& world, ObjectHandle actor) noexcept {
    if (world_ != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ExtensionReceiver* known = receivers_.Find(actor);
    if (known == nullptr || known->regenerating) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (world.IsEndedForRegeneration(actor)) {
        // 새 Actor와 그 컴포넌트가 곧 이 기록을 이어받는다(RemapHandles).
        known->regenerating = true;
        return Result<void>::Success();
    }

    Array<TypeId> chain(allocator_);
    if (auto read = ReadClassChain(known->actorClass, chain); !read) {
        return read;
    }

    // 먼저 목록에서 뺀다. 처리기가 다시 부르거나 새 요청이 이 Actor를 만나지 않는다.
    const ExtensionReceiver removed(Move(*known));
    receivers_.Erase(actor);
    for (const TypeId receiverClass : chain) {
        for (const CreatedComponent& created : removed.created) {
            if (created.receiverClass == receiverClass) {
                DestroyCreated(actor, created.component);
            }
        }

        Announce(receiverClass, actor, ExtensionReceiverRemoved.Id(), nullptr);
    }

    return Result<void>::Success();
}

void ActorExtensionState::PruneReceivers() noexcept {
    World& world = *world_;
    auto erased = receivers_.EraseIf(
        [&world](const ObjectHandle& actor, const ExtensionReceiver& receiver) noexcept {
            return !receiver.regenerating && !world.HasActor(actor);
        });
    pruneAt_ = math::Max(MinPruneCount, receivers_.Count() * 2);
    if (erased && erased.Value() != 0 && !leakReported_) {
        leakReported_ = true;
        Log::Warning(LogModularGameplay,
                     "{Count} actors of World {World} were destroyed without "
                     "RemoveExtensionReceiver; call it from OnDestroy",
                     erased.Value(), world.Name());
    }
}

Result<void> ActorExtensionState::CollectReceivers(TypeId receiverClass,
                                                   Array<ReceiverKey>& out) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    PruneReceivers();
    for (auto [actor, receiver] : receivers_) {
        if (receiver.regenerating) {
            continue;
        }

        if (receiverClass != TypeId{}) {
            // 아직 등록되지 않은 클래스의 Actor는 있을 수 없다.
            auto derived = types_.IsA(receiver.actorClass, receiverClass);
            if (!derived || !derived.Value()) {
                continue;
            }
        }

        if (auto pushed = out.TryPushBack(ReceiverKey{actor, receiver.serial}); !pushed) {
            return pushed;
        }
    }

    algo::Sort(out.View(), [](const ReceiverKey& left, const ReceiverKey& right) noexcept {
        return left.serial < right.serial;
    });
    return Result<void>::Success();
}

uint32 ActorExtensionState::RemapHandles(void* owner, ActorRegenerationRemap remap,
                                         void* user) noexcept {
    auto& state = *static_cast<ActorExtensionState*>(owner);
    World& world = *state.world_;
    uint32 changed = 0;
    Array<ObjectHandle> moving(state.allocator_);
    usize unmoved = 0;
    for (auto [actor, receiver] : state.receivers_) {
        for (usize index = 0; index < receiver.created.Size();) {
            ObjectHandle& component = receiver.created[index].component;
            const uint32 moved = RemapRegenerationHandle(component, remap, user);
            changed += moved;
            // 새 revision에서 만들지 못한 컴포넌트는 잊는다. 이어받는 Actor가 다시 만든다.
            if (moved == 0 && world.IsEndedForRegeneration(component)) {
                (void)receiver.created.TryRemoveAt(index);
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
            ++unmoved;
        }
    }

    for (const ObjectHandle old : moving) {
        ObjectHandle fresh = old;
        ExtensionReceiver receiver(Move(*state.receivers_.Find(old)));
        state.receivers_.Erase(old);
        // 만들지 못한 Actor의 기록은 버린다.
        if (RemapRegenerationHandle(fresh, remap, user) == 0) {
            continue;
        }

        // 옛 Actor가 RemoveReceiver를 부르지 않았어도 새 Actor가 이어받는다.
        receiver.regenerating = true;
        if (state.receivers_.Insert(fresh, Move(receiver))) {
            ++changed;
        } else {
            ++unmoved;
        }
    }

    if (unmoved != 0) {
        Log::Error(LogModularGameplay,
                   "{Count} regenerated actors of World {World} lost the record of the components "
                   "that were requested for them (out of memory)",
                   unmoved, world.Name());
    }

    return changed;
}

// --- 요청 ---

Result<void> ActorExtensionState::CheckReceiverClass(TypeId receiverClass) const noexcept {
    const TypeId root = ObjectTypeIdOf<Actor>();
    if (receiverClass == TypeId{} || receiverClass == root) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 아직 등록되지 않은 클래스(스크립트)는 받는다.
    auto lease = types_.AcquireDerivedClass(receiverClass, root);
    return lease || lease.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                         : Result<void>::Failure(lease.Error());
}

ComponentRequest* ActorExtensionState::FindRequest(TypeId receiverClass,
                                                   TypeId componentClass) noexcept {
    ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr) {
        return nullptr;
    }

    for (ComponentRequest& request : entry->requests) {
        if (request.componentClass == componentClass) {
            return &request;
        }
    }

    return nullptr;
}

void ActorExtensionState::DropEmptyClass(TypeId receiverClass) noexcept {
    const ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry != nullptr && entry->IsEmpty()) {
        classes_.Erase(receiverClass);
    }
}

Result<void> ActorExtensionState::AddRequest(TypeId receiverClass, TypeId componentClass,
                                             ComponentRequestFlags flags) noexcept {
    if (auto checked = CheckReceiverClass(receiverClass); !checked) {
        return checked;
    }

    if (componentClass == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto lease = types_.AcquireDerivedClass(componentClass, ObjectTypeIdOf<Component>());
        lease) {
        if (HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    } else if (lease.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(lease.Error());
    }

    if (ComponentRequest* same = FindRequest(receiverClass, componentClass)) {
        if (same->flags != flags) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++same->count;
        return Result<void>::Success();
    }

    // 요청을 넣기 전에 붙일 Actor를 모은다. 모으지 못하면 아무것도 바뀌지 않는다.
    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(receiverClass, receivers); !collected) {
        return collected;
    }

    auto entry = classes_.FindOrAdd(receiverClass, ReceiverClass(allocator_));
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    ComponentRequest request;
    request.componentClass = componentClass;
    request.serial = nextSerial_++;
    request.count = 1;
    request.flags = flags;
    if (auto pushed = entry.Value().value->requests.TryPushBack(request); !pushed) {
        DropEmptyClass(receiverClass);
        return pushed;
    }

    for (const ReceiverKey& key : receivers) {
        Attach(key, receiverClass, request);
    }

    return Result<void>::Success();
}

void ActorExtensionState::ReleaseRequest(TypeId receiverClass, TypeId componentClass) noexcept {
    ComponentRequest* request = FindRequest(receiverClass, componentClass);
    if (request == nullptr || --request->count != 0) {
        return;
    }

    ReceiverClass& entry = *classes_.Find(receiverClass);
    (void)entry.requests.TryRemoveAt(static_cast<usize>(request - entry.requests.Data()));
    DropEmptyClass(receiverClass);
    if (world_ == nullptr) {
        return;
    }

    // 파괴 요청은 게임 코드를 부르지 않으므로 도는 동안 목록이 그대로다.
    for (auto [actor, receiver] : receivers_) {
        // 재생성 중인 Actor의 컴포넌트는 새 것으로 옮겨진 뒤 AddReceiver가 지운다.
        if (receiver.regenerating) {
            continue;
        }

        for (usize index = 0; index < receiver.created.Size(); ++index) {
            const CreatedComponent created = receiver.created[index];
            if (created.receiverClass == receiverClass &&
                created.componentClass == componentClass) {
                (void)receiver.created.TryRemoveAt(index);
                DestroyCreated(actor, created.component);
                break;
            }
        }
    }
}

// --- 붙이기 ---

void ActorExtensionState::AttachRequests(const ReceiverKey& key, TypeId receiverClass) noexcept {
    const ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr || entry->requests.IsEmpty()) {
        return;
    }

    Array<ComponentRequest> requests(allocator_);
    if (auto copied = requests.TryAppend(entry->requests.View()); !copied) {
        Log::Error(LogModularGameplay,
                   "Actor #{Actor} did not get the {Count} components that were requested for one "
                   "of its classes: {Error}",
                   key.actor.slot, entry->requests.Size(), ErrorCodeName(copied.Error()));
        return;
    }

    for (const ComponentRequest& request : requests) {
        Attach(key, receiverClass, request);
    }
}

void ActorExtensionState::Attach(const ReceiverKey& key, TypeId receiverClass,
                                 const ComponentRequest& request) noexcept {
    World* const world = world_;
    // 앞의 게임 코드가 수신이나 요청을 그만두었거나, 새 요청이 이미 이 Actor에 붙였을 수 있다.
    if (world == nullptr || !IsReceiving(key) || IsPendingDestroy(*world, key.actor)) {
        return;
    }

    const ComponentRequest* live = FindRequest(receiverClass, request.componentClass);
    if (live == nullptr || live->serial != request.serial) {
        return;
    }

    for (const CreatedComponent& created : receivers_.Find(key.actor)->created) {
        if (created.receiverClass == receiverClass &&
            created.componentClass == request.componentClass) {
            return;
        }
    }

    const auto fail = [&](ErrorCode error) noexcept {
        Log::Error(LogModularGameplay,
                   "Requested component {Component} could not be added to actor #{Actor}: {Error}",
                   request.componentClass, key.actor.slot, ErrorCodeName(error));
    };
    if (request.flags != ComponentRequestFlags::None) {
        auto covered = IsAlreadyCovered(key.actor, request);
        if (!covered) {
            fail(covered.Error());
            return;
        }

        if (covered.Value()) {
            return;
        }
    }

    auto added = world->AddComponentDeferred(key.actor, request.componentClass);
    if (!added) {
        fail(added.Error());
        return;
    }

    // 기록을 먼저 남긴다. 컴포넌트의 OnAwake가 요청을 놓아도 지울 수 있다.
    const ObjectHandle component = added.Value();
    auto recorded = receivers_.Find(key.actor)->created.TryPushBack(
        CreatedComponent{component, receiverClass, request.componentClass});
    if (!recorded) {
        (void)world->DestroyComponent(component);
        fail(recorded.Error());
        return;
    }

    if (auto attached = AttachToRoot(key.actor, component); !attached) {
        ForgetCreated(key.actor, component);
        (void)world->DestroyComponent(component);
        fail(attached.Error());
        return;
    }

    auto finished = world->FinishAddingComponent(component);
    if (finished) {
        return;
    }

    // OnAwake 안에서 요청을 놓았으면 이미 기록에서 빠졌다. 실패가 아니다.
    const ExtensionReceiver* receiver = receivers_.Find(key.actor);
    bool wanted = false;
    if (receiver != nullptr) {
        for (const CreatedComponent& created : receiver->created) {
            wanted = wanted || created.component == component;
        }
    }

    if (wanted) {
        ForgetCreated(key.actor, component);
        fail(finished.Error());
    }
}

Result<bool> ActorExtensionState::IsAlreadyCovered(ObjectHandle actor,
                                                   const ComponentRequest& request) noexcept {
    World& world = *world_;
    auto requested = types_.Acquire(request.componentClass);
    if (!requested) {
        return Result<bool>::Failure(requested.Error());
    }

    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<bool>::Failure(count.Error());
    }

    Array<ObjectHandle> components(allocator_);
    if (auto sized = components.TryResize(count.Value()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    if (auto read = world.GetComponents(actor, components.View()); !read) {
        return Result<bool>::Failure(read.Error());
    }

    ObjectAccessScope scope(world.Access());
    for (const ObjectHandle component : components) {
        auto state = world.GetComponentState(component);
        if (!state || state.Value() == ComponentState::PendingDestroy) {
            continue;
        }

        auto existing = world.Objects().AcquireType(world.Access(), component);
        if (!existing) {
            return Result<bool>::Failure(existing.Error());
        }

        if (HasFlag(request.flags, ComponentRequestFlags::AddUnique) &&
            existing.Value().IsA(request.componentClass)) {
            return Result<bool>::Success(true);
        }

        if (HasFlag(request.flags, ComponentRequestFlags::AddIfNotChild) &&
            requested.Value().IsA(existing.Value().Id())) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> ActorExtensionState::AttachToRoot(ObjectHandle actor,
                                               ObjectHandle component) noexcept {
    World& world = *world_;
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 새 컴포넌트가 root가 됐으면 붙일 곳이 없다.
    if (root.Value().IsNull() || root.Value() == component) {
        return Result<void>::Success();
    }

    const ObjectHandle parent = root.Value();
    auto attached = world.With<SceneComponent>(
        component, [parent](SceneComponent& scene) noexcept { return scene.AttachTo(parent); });
    // transform이 없는 컴포넌트는 붙이지 않는다.
    return attached || attached.Error() != ErrorCode::TypeMismatch ? Move(attached)
                                                                   : Result<void>::Success();
}

void ActorExtensionState::ForgetCreated(ObjectHandle actor, ObjectHandle component) noexcept {
    ExtensionReceiver* receiver = receivers_.Find(actor);
    if (receiver == nullptr) {
        return;
    }

    for (usize index = 0; index < receiver->created.Size(); ++index) {
        if (receiver->created[index].component == component) {
            (void)receiver->created.TryRemoveAt(index);
            return;
        }
    }
}

void ActorExtensionState::DropReleasedComponents(ObjectHandle actor) noexcept {
    Array<CreatedComponent>& created = receivers_.Find(actor)->created;
    for (usize index = 0; index < created.Size();) {
        const CreatedComponent item = created[index];
        if (FindRequest(item.receiverClass, item.componentClass) != nullptr) {
            ++index;
            continue;
        }

        (void)created.TryRemoveAt(index);
        DestroyCreated(actor, item.component);
    }
}

void ActorExtensionState::DestroyCreated(ObjectHandle actor, ObjectHandle component) noexcept {
    // Actor가 사라지는 중이면 컴포넌트도 함께 사라진다.
    if (IsPendingDestroy(*world_, actor)) {
        return;
    }

    auto destroyed = world_->DestroyComponent(component);
    // 게임이 먼저 지웠으면 할 일이 없다.
    if (!destroyed && !IsGone(destroyed.Error())) {
        Log::Warning(LogModularGameplay,
                     "Requested component #{Component} of actor #{Actor} could not be removed: "
                     "{Error}",
                     component.slot, actor.slot, ErrorCodeName(destroyed.Error()));
    }
}

// --- 확장 event ---

Result<uint64> ActorExtensionState::AddHandler(TypeId receiverClass,
                                               ExtensionHandler&& handler) noexcept {
    if (!handler) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckReceiverClass(receiverClass); !checked) {
        return Result<uint64>::Failure(checked.Error());
    }

    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(receiverClass, receivers); !collected) {
        return Result<uint64>::Failure(collected.Error());
    }

    auto entry = classes_.FindOrAdd(receiverClass, ReceiverClass(allocator_));
    if (!entry) {
        return Result<uint64>::Failure(entry.Error());
    }

    const uint64 serial = nextSerial_++;
    auto made = SharedPtr<ExtensionHandlerEntry>::TryMake(allocator_, serial, Move(handler));
    if (!made) {
        DropEmptyClass(receiverClass);
        return Result<uint64>::Failure(made.Error());
    }

    const SharedPtr<ExtensionHandlerEntry> added = made.Value();
    if (auto pushed = entry.Value().value->handlers.TryPushBack(added); !pushed) {
        DropEmptyClass(receiverClass);
        return Result<uint64>::Failure(pushed.Error());
    }

    for (const ReceiverKey& key : receivers) {
        if (IsReceiving(key) && !Invoke(*added, key.actor, ExtensionHandlerAdded.Id())) {
            break;
        }
    }

    return Result<uint64>::Success(serial);
}

void ActorExtensionState::ReleaseHandler(TypeId receiverClass, uint64 serial) noexcept {
    ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr) {
        return;
    }

    SharedPtr<ExtensionHandlerEntry> removed;
    for (usize index = 0; index < entry->handlers.Size(); ++index) {
        if (entry->handlers[index]->serial == serial) {
            removed = entry->handlers[index];
            (void)entry->handlers.TryRemoveAt(index);
            break;
        }
    }

    if (!removed) {
        return;
    }

    removed->removed = true;
    DropEmptyClass(receiverClass);
    Array<ReceiverKey> receivers(allocator_);
    if (auto collected = CollectReceivers(receiverClass, receivers); !collected) {
        Log::Error(LogModularGameplay,
                   "A removed extension handler was not told about the remaining actors: {Error}",
                   ErrorCodeName(collected.Error()));
        return;
    }

    for (const ReceiverKey& key : receivers) {
        if (IsReceiving(key) && !Invoke(*removed, key.actor, ExtensionHandlerRemoved.Id())) {
            return;
        }
    }
}

Result<void> ActorExtensionState::SendEvent(World& world, ObjectHandle actor,
                                            tags::TagId event) noexcept {
    if (world_ != &world || !event.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ExtensionReceiver* receiver = receivers_.Find(actor);
    if (receiver == nullptr || receiver->regenerating) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ReceiverKey key{actor, receiver->serial};
    Array<TypeId> chain(allocator_);
    if (auto read = ReadClassChain(receiver->actorClass, chain); !read) {
        return read;
    }

    for (const TypeId receiverClass : chain) {
        if (auto sent = Deliver(receiverClass, actor, event, &key); !sent) {
            return sent;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorExtensionState::Deliver(TypeId receiverClass, ObjectHandle actor,
                                          tags::TagId event,
                                          const ReceiverKey* receiving) noexcept {
    const ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr || entry->handlers.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<SharedPtr<ExtensionHandlerEntry>> handlers(allocator_);
    if (auto copied = handlers.TryAppend(entry->handlers.View()); !copied) {
        return copied;
    }

    for (const SharedPtr<ExtensionHandlerEntry>& handler : handlers) {
        if (receiving != nullptr && !IsReceiving(*receiving)) {
            return Result<void>::Success();
        }

        if (!handler->removed && !Invoke(*handler, actor, event)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    return Result<void>::Success();
}

void ActorExtensionState::Announce(TypeId receiverClass, ObjectHandle actor, tags::TagId event,
                                   const ReceiverKey* receiving) noexcept {
    auto sent = Deliver(receiverClass, actor, event, receiving);
    // 깊이 상한은 Invoke가 이미 남겼다. 알림을 못 보내도 수신은 그대로다.
    if (!sent && sent.Error() != ErrorCode::CapacityExceeded) {
        Log::Error(LogModularGameplay,
                   "Extension handlers were not told that actor #{Actor} started or stopped "
                   "receiving: {Error}",
                   actor.slot, ErrorCodeName(sent.Error()));
    }
}

bool ActorExtensionState::Invoke(ExtensionHandlerEntry& entry, ObjectHandle actor,
                                 tags::TagId event) noexcept {
    if (tooDeep_) {
        return false;
    }

    if (depth_ >= MaxExtensionEventDepth) {
        // 갈래마다 상한까지 다시 내려가면 끝나지 않는다. 바깥까지 모두 멈춘다.
        tooDeep_ = true;
        Log::Error(LogModularGameplay,
                   "Extension handlers of actor #{Actor} call each other more than {Limit} levels "
                   "deep; the pending events are dropped",
                   actor.slot, MaxExtensionEventDepth);
        return false;
    }

    ++depth_;
    entry.handler(*world_, actor, event);
    --depth_;
    const bool delivered = !tooDeep_;
    if (depth_ == 0) {
        tooDeep_ = false;
    }

    return delivered;
}

// --- 진단 ---

Result<void> ActorExtensionState::AppendTypeName(StringBuilderBase& text,
                                                 TypeId type) const noexcept {
    auto lease = types_.Acquire(type);
    if (!lease) {
        return text.TryAppendFormat("{} (not registered)", type);
    }

    const auto& name = lease.Value().Schema().toolName;
    return text.TryAppend(StringView(name.Data(), name.Size()));
}

Result<void> ActorExtensionState::Describe(StringBuilderBase& text) const noexcept {
    // 첫 실패를 쥐고 끝까지 부른다.
    Result<void> written = Result<void>::Success();
    const auto keep = [&written](Result<void>&& next) noexcept {
        if (written && !next) {
            written = Move(next);
        }
    };

    // 컴포넌트 수는 요청마다 센다.
    const auto countCreated = [this](TypeId receiverClass, TypeId componentClass) noexcept {
        usize count = 0;
        for (auto [actor, receiver] : receivers_) {
            for (const CreatedComponent& created : receiver.created) {
                count += created.receiverClass == receiverClass &&
                                 created.componentClass == componentClass
                             ? 1
                             : 0;
            }
        }

        return count;
    };

    // 해시 순서가 아니라 늘 같은 순서로 쓴다.
    Array<TypeId> classes(allocator_);
    for (auto [receiverClass, entry] : classes_) {
        keep(classes.TryPushBack(receiverClass));
    }

    algo::Sort(classes.View(), [](const TypeId& left, const TypeId& right) noexcept {
        return left.high != right.high ? left.high < right.high : left.low < right.low;
    });
    keep(text.TryAppendFormat("receiver classes: {}\n", classes.Size()));
    for (const TypeId receiverClass : classes) {
        const ReceiverClass& entry = *classes_.Find(receiverClass);
        keep(text.TryAppend("  "));
        keep(AppendTypeName(text, receiverClass));
        keep(text.TryAppendFormat(": {} handlers\n", entry.handlers.Size()));
        for (const ComponentRequest& request : entry.requests) {
            keep(text.TryAppend("    "));
            keep(AppendTypeName(text, request.componentClass));
            keep(text.TryAppendFormat(
                " requested {} times, {} components{}{}\n", request.count,
                countCreated(receiverClass, request.componentClass),
                HasFlag(request.flags, ComponentRequestFlags::AddUnique) ? ", unique" : "",
                HasFlag(request.flags, ComponentRequestFlags::AddIfNotChild) ? ", if not child"
                                                                             : ""));
        }
    }

    Array<ReceiverKey> receivers(allocator_);
    for (auto [actor, receiver] : receivers_) {
        keep(receivers.TryPushBack(ReceiverKey{actor, receiver.serial}));
    }

    algo::Sort(receivers.View(), [](const ReceiverKey& left, const ReceiverKey& right) noexcept {
        return left.serial < right.serial;
    });
    keep(text.TryAppendFormat("receivers: {}\n", receivers.Size()));
    for (const ReceiverKey& key : receivers) {
        const ExtensionReceiver& receiver = *receivers_.Find(key.actor);
        keep(text.TryAppendFormat("  #{} ", key.actor.slot));
        keep(AppendTypeName(text, receiver.actorClass));
        keep(text.TryAppend(":"));
        for (const CreatedComponent& created : receiver.created) {
            keep(text.TryAppendFormat(" #{} ", created.component.slot));
            keep(AppendTypeName(text, created.componentClass));
        }

        keep(text.TryAppend("\n"));
    }

    return written;
}

} // namespace rocks::detail
