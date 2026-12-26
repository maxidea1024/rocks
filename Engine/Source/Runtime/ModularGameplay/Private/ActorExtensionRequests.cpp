#include "ActorExtensionState.h"

#include "ModularGameplayLog.h"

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

// 컴포넌트 요청과 붙이기다(Docs/Design/ModularGameplay 3.3–3.5절).
namespace rocks::detail {

namespace {

// 요청 하나가 남기는 붙이기 실패 로그의 상한이다.
constexpr uint32 MaxFailureLogs = 8;

// 이미 사라졌다는 오류인지다.
bool IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

} // namespace

Result<void> ActorExtensionState::CheckReceiverClass(TypeId receiverClass) const noexcept {
    const TypeId root = ObjectTypeIdOf<Actor>();
    if (receiverClass == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (receiverClass == root) {
        return Result<void>::Success();
    }

    // 아직 등록되지 않은 클래스(스크립트)는 받는다.
    auto lease = types_.AcquireDerivedClass(receiverClass, root);
    return lease || lease.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                         : Result<void>::Failure(lease.Error());
}

const ComponentRequest* ActorExtensionState::FindRequest(TypeId receiverClass,
                                                         TypeId componentClass) const noexcept {
    const ReceiverClass* entry = classes_.Find(receiverClass);
    if (entry == nullptr) {
        return nullptr;
    }

    for (const ComponentRequest& request : entry->requests) {
        if (request.componentClass == componentClass) {
            return &request;
        }
    }

    return nullptr;
}

ComponentRequest* ActorExtensionState::FindRequest(TypeId receiverClass,
                                                   TypeId componentClass) noexcept {
    const auto& self = *this;
    return const_cast<ComponentRequest*>(self.FindRequest(receiverClass, componentClass));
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

    // 모든 수신 Actor에 붙이는 요청은 거의 늘 실수라 막는다(3.3절).
    if (componentClass == TypeId{} || receiverClass == ObjectTypeIdOf<Actor>()) {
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

    // 파괴 요청은 게임 코드를 부르지 않으므로 도는 동안 목록이 그대로다. 사라진 Actor의 기록도
    // 고친다. 재생성 중인 Actor의 컴포넌트는 옮겨진 뒤 이어받는 쪽이 지운다.
    for (auto [actorClass, group] : groups_) {
        if (!group->chain->classes.Contains(receiverClass)) {
            continue;
        }

        for (const ReceiverKey& key : group->receivers) {
            ExtensionReceiver* receiver = key.serial != 0 ? receivers_.Find(key.actor) : nullptr;
            if (receiver == nullptr || receiver->ended ||
                world_->IsEndedForRegeneration(key.actor)) {
                continue;
            }

            for (usize index = 0; index < receiver->created.Size(); ++index) {
                const CreatedComponent created = receiver->created[index];
                if (created.receiverClass == receiverClass &&
                    created.componentClass == componentClass) {
                    (void)receiver->created.TryRemoveAt(index);
                    DestroyCreated(key.actor, created.component);
                    break;
                }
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
    if (world == nullptr || !IsReceiving(key) || world->IsDestroyRequested(key.actor)) {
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
        ReportFailure(key, receiverClass, request, error);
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

void ActorExtensionState::ReportFailure(const ReceiverKey& key, TypeId receiverClass,
                                        const ComponentRequest& request, ErrorCode error) noexcept {
    // 붙이는 동안 요청이 사라졌을 수 있다.
    ComponentRequest* live = FindRequest(receiverClass, request.componentClass);
    const uint32 failures =
        live != nullptr && live->serial == request.serial ? ++live->failures : 1;
    if (failures > MaxFailureLogs) {
        return;
    }

    Log::Error(
        LogModularGameplay,
        "Requested component {Component} could not be added to actor #{Actor}: {Error}{Rest}",
        request.componentClass, key.actor.slot, ErrorCodeName(error),
        failures == MaxFailureLogs ? " (further failures of this request are not logged)" : "");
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
        // 스크립트가 방금 지운 것은 아직 살아 있어도 없는 것으로 본다. 껐다가 바로 켤 수 있다.
        if (world.IsDestroyRequested(component)) {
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
    ExtensionReceiver& receiver = *receivers_.Find(actor);
    const Array<TypeId>& classes = receiver.group->chain->classes;
    for (usize index = 0; index < receiver.created.Size();) {
        const CreatedComponent item = receiver.created[index];
        if (FindRequest(item.receiverClass, item.componentClass) != nullptr &&
            classes.Contains(item.receiverClass)) {
            ++index;
            continue;
        }

        (void)receiver.created.TryRemoveAt(index);
        DestroyCreated(actor, item.component);
    }
}

void ActorExtensionState::DestroyCreated(ObjectHandle actor, ObjectHandle component) noexcept {
    // Actor가 사라지는 중이면 컴포넌트도 함께 사라진다.
    if (!world_->HasActor(actor) || world_->IsPendingDestroy(actor)) {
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

} // namespace rocks::detail
