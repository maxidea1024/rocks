#include "ChildActorTemplateApply.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// ChildActorComponent가 가진 자식 Actor의 수명이다(Docs/Design/EngineRuntime 47장). 부모와 자식의
// 연결은 장부에만 있다: 자식 레코드의 parentComponent와 컴포넌트 레코드의 childActor다.
namespace rocks {

namespace world_child_actors_cpp {
namespace {

// 옛 자식에 붙어 있던 다른 Actor의 컴포넌트다.
struct ChildActorGuest {
    explicit ChildActorGuest(Allocator& allocator) noexcept : socket(allocator) {
    }

    ObjectHandle component;
    String socket;
    Transform relative;
};

// 붙은 뒤에도 월드 scale이 world가 되는 상대 scale이다. 부모 scale에 0이 있으면 되돌릴 수 없어
// fallback을 쓴다.
Vec3d RelativeScaleFor(const Vec3d& world, const Vec3d& parent, const Vec3d& fallback) noexcept {
    if (parent.x == 0.0 || parent.y == 0.0 || parent.z == 0.0) {
        return fallback;
    }

    return Vec3d(world.x / parent.x, world.y / parent.y, world.z / parent.z);
}

} // namespace
} // namespace world_child_actors_cpp

ObjectHandle World::ParentComponentOf(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->parentComponent.IsNull() ||
        FindComponentRecord(record->parentComponent) == nullptr) {
        return {};
    }

    return record->parentComponent;
}

ObjectHandle World::ParentActorOf(ObjectHandle actor) const noexcept {
    const ComponentRecord* entry = FindComponentRecord(ParentComponentOf(actor));
    return entry != nullptr ? entry->actor : ObjectHandle{};
}

ObjectHandle World::ChildActorOf(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = FindComponentRecord(component);
    return entry != nullptr ? entry->childActor : ObjectHandle{};
}

Result<void> World::AppendChildActors(ObjectHandle actor, Array<ObjectHandle>& out) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!record->hasChildActors) {
        return Result<void>::Success();
    }

    for (const ObjectHandle component : record->components) {
        const ObjectHandle child = ChildActorOf(component);
        if (child.IsNull()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(child); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool World::IsReceivedChildActor(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->receivedChild && !record->parentComponent.IsNull();
}

Result<void> World::CollectChildActors(ObjectHandle actor, bool includeDescendants,
                                       Array<ObjectHandle>& out) const noexcept {
    const usize first = out.Size();
    if (auto added = AppendChildActors(actor, out); !added) {
        return added;
    }

    for (usize index = first; includeDescendants && index < out.Size(); ++index) {
        if (auto added = AppendChildActors(out[index], out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> World::CheckChildActorChain(ObjectHandle owner, TypeId type) noexcept {
    uint32 depth = 0;
    for (ObjectHandle ancestor = owner; !ancestor.IsNull(); ancestor = ParentActorOf(ancestor)) {
        auto lease = objects_.AcquireType(Access(), ancestor);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        // UE와 같이 정확히 같은 클래스만 본다. 서로 다른 파생이 도는 고리는 깊이가 끝낸다.
        if (lease.Value().Id() == type) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Actor #{Actor} cannot have a child actor of a class that is already one of "
                       "its parents, because that would create actors without end",
                       owner.slot);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (++depth > ChildActorComponent::MaxChildActorDepth) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Actor #{Actor} cannot have a child actor, because child actors are nested "
                       "more than {Limit} levels deep",
                       owner.slot, ChildActorComponent::MaxChildActorDepth);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> World::MakeChildActor(ObjectHandle component,
                                           const ChildActorConfigure& configure) noexcept {
    using namespace world_child_actors_cpp;
    struct Request {
        ObjectHandle owner;
        TypeId type;
        Transform at;
        bool setsOwner = false;
    };

    auto read = With<ChildActorComponent>(component, [](ChildActorComponent& value) noexcept {
        return Request{value.GetOwner(), value.ChildActorClass().Id(),
                       value.WorldTransformOrComponents(), value.setsChildOwner};
    });
    if (!read) {
        return Result<ObjectHandle>::Failure(read.Error());
    }

    const Request request = read.Value();
    if (IsPendingDestroyRecord(component) || IsPendingDestroyRecord(request.owner)) {
        return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
    }

    // 옛 자식은 프레임 끝까지 남으므로 거기 붙은 다른 Actor를 지금 적어 둔다.
    Array<ChildActorGuest> guests(allocator_);
    const ObjectHandle previous = ChildActorOf(component);
    if (const ActorRecord* received = FindActorRecord(previous);
        received != nullptr && received->receivedChild && !hasAuthority_) {
        // 받은 자식이 있는 자리는 서버가 정한다. 컴포넌트의 클래스는 서버의 것과 다를 수
        // 있다(47.15절).
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (!previous.IsNull() && request.type != TypeId{}) {
        Array<ObjectHandle> attached(allocator_);
        if (auto listed = ListActorsAttachedTo(previous, attached); !listed) {
            return Result<ObjectHandle>::Failure(listed.Error());
        }

        for (const ObjectHandle guest : attached) {
            auto slot = guests.TryEmplaceBack(allocator_);
            if (!slot) {
                return Result<ObjectHandle>::Failure(slot.Error());
            }

            ChildActorGuest& entry = *slot.Value();
            entry.component = guest;
            auto copied = With<SceneComponent>(guest, [&entry](SceneComponent& scene) noexcept {
                entry.relative = scene.RelativeTransform();
                return entry.socket.TryAssign(scene.AttachSocketName());
            });
            if (!copied) {
                return Result<ObjectHandle>::Failure(copied.Error());
            }
        }
    }

    if (auto released = ReleaseChildActor(component); !released) {
        return Result<ObjectHandle>::Failure(released.Error());
    }

    if (request.type == TypeId{}) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    if (auto checked = CheckChildActorChain(request.owner, request.type); !checked) {
        return Result<ObjectHandle>::Failure(checked.Error());
    }

    SpawnParams params;
    params.level = FindActorRecord(request.owner)->level;
    params.transform = request.at;
    params.hasTransform = request.at.IsValid();
    params.transient = true;
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    params.owner = request.setsOwner ? request.owner : ObjectHandle{};
#if ROCKS_WITH_EDITOR_DATA
    params.editorPreview = IsEditorPreviewActor(request.owner);
#endif
    ChildActorTemplateApply apply(allocator_);
    {
        auto type = objects_.Types().Acquire(request.type);
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        auto built = With<ChildActorComponent>(
            component, [this, &apply, &type](ChildActorComponent& value) noexcept {
                return apply.Build(*this, type.Value(), value.ChildActorTemplate());
            });
        if (!built) {
            return Result<ObjectHandle>::Failure(built.Error());
        }
    }

    apply.AddTo(params);
    auto place = PlaceChildActor(request.owner, component);
    if (!place) {
        return Result<ObjectHandle>::Failure(place.Error());
    }

    auto spawned = SpawnActorPlaced(request.type, params, nullptr, &place.Value());
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle child = spawned.Value();
    const auto fail = [this, child](ErrorCode error) noexcept {
        (void)DestroyActorFor(child, EndPlayReason::Destroyed);
        return Result<ObjectHandle>::Failure(error);
    };

    auto prepared = With<Actor>(child, [this](Actor& value) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        value.SetListedInOutliner(false);
#endif
        // 복제하는 자식은 서버가 만들어 보낸다(47.7절).
        return hasAuthority_ || !value.replication_.enabled;
    });
    if (!prepared || !prepared.Value()) {
        return fail(prepared ? ErrorCode::Unsupported : prepared.Error());
    }

    FindActorRecord(child)->parentComponent = component;
    FindActorRecord(request.owner)->hasChildActors = true;
    ComponentRecord& maker = *FindComponentRecord(component);
    maker.childActor = child;
    FindActorRecord(child)->childNumber = ++maker.childActorsMade;
    AnnounceSavedChild(child, request.type, place.Value());
    Vec3d classScale = Vec3d::One();
    (void)With<SceneComponent>(RootOf(child), [&classScale](SceneComponent& scene) noexcept {
        classScale = scene.RelativeTransform().scale;
    });
    if (configure.function != nullptr) {
        configure.function(configure.user, *this, child);
    }

    if (auto finished = FinishSpawning(child); !finished) {
        return fail(finished.Error());
    }

    // 자식의 hook이 자식, 이 컴포넌트, 부모 Actor를 없애거나 자식을 바꿨을 수 있다. 그래도
    // FinishSpawning은 성공이다.
    const auto isCurrent = [this, child, component, owner = request.owner]() noexcept {
        return ChildActorOf(component) == child && !IsPendingDestroyRecord(child) &&
               !IsPendingDestroyRecord(component) && !IsPendingDestroyRecord(owner);
    };
    if (!isCurrent()) {
        return fail(ErrorCode::Destroyed);
    }

    if (auto attached = AttachChildActor(child, component, classScale); !attached) {
        // 게임이 없앤 것이 아니다. 저장된 값은 다음에 다시 쓴다(47.14절).
        FailActor(child);
        return Result<ObjectHandle>::Failure(attached.Error());
    }

    if (!isCurrent()) {
        return fail(ErrorCode::Destroyed);
    }

    for (const ChildActorGuest& guest : guests) {
        const ObjectHandle root = RootOf(child);
        auto moved = With<SceneComponent>(guest.component, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(root, guest.socket.View(), guest.relative, MaxSize);
        });
        if (!moved) {
            LogContextScope context("World", Name());
            Log::Warning(LogWorld,
                         "Component #{Component} could not move from the previous child actor to "
                         "the new one ({Error})",
                         guest.component.slot, ErrorCodeName(moved.Error()));
        }
    }

    (void)With<ChildActorComponent>(component, [this, child](ChildActorComponent& value) noexcept {
        value.childActorCreated.Broadcast({Objects(), Access(), value.Handle()},
                                          WeakObjectRef<Actor>(child));
    });
    if (!isCurrent()) {
        return fail(ErrorCode::Destroyed);
    }

    return Result<ObjectHandle>::Success(child);
}

Result<void> World::AttachChildActor(ObjectHandle child, ObjectHandle component,
                                     const Vec3d& classScale) noexcept {
    using namespace world_child_actors_cpp;
    if (RootOf(child).IsNull()) {
        auto added = AddComponent<SceneComponent>(child);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto rooted = With<Actor>(child, [root = added.Value()](Actor& value) noexcept {
            return value.SetRootComponent(root);
        });
        if (!rooted) {
            return rooted;
        }

        // 루트가 없어 쓰지 못한 생성 Transform을 쓴다. 부모의 scale이 여기 들어 있다.
        if (auto placed = ApplySpawnTransform(child); !placed) {
            return placed;
        }
    }

    auto parent = With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        Transform at = scene.WorldTransformOrComponents();
        at.scale = scene.WorldScale3D();
        return at;
    });
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    // 위치와 회전은 컴포넌트에 맞추고 월드 scale은 지킨다(UE SnapToTargetNotIncludingScale).
    // AttachTo는 깨어난 Static 컴포넌트를 거부하므로 Mobility를 보지 않는 RestoreAttachment로
    // 잇는다(47.4절).
    const Transform& frame = parent.Value();
    return With<SceneComponent>(RootOf(child), [&](SceneComponent& root) noexcept {
        const Vec3d scale = root.WorldScale3D();
        Transform relative;
        relative.translation = root.IsAbsoluteLocation() ? frame.translation : Vec3d::Zero();
        relative.rotation = root.IsAbsoluteRotation() ? frame.rotation : Quatd::Identity();
        relative.scale =
            root.IsAbsoluteScale() ? scale : RelativeScaleFor(scale, frame.scale, classScale);
        return root.RestoreAttachment(component, StringView(), relative, MaxSize);
    });
}

Result<void> World::ListActorsAttachedTo(ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> children(allocator_);
    for (usize index = 0;; ++index) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr || index >= record->components.Size()) {
            return Result<void>::Success();
        }

        children.Clear();
        auto listed = With<SceneComponent>(record->components[index],
                                           [&children](SceneComponent& scene) noexcept {
                                               return children.TryAppend(scene.Children());
                                           });
        if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
            return listed;
        }

        for (const ObjectHandle child : children) {
            const ComponentRecord* entry = FindComponentRecord(child);
            // 이 Actor가 만든 자식은 이 Actor와 함께 없어진다.
            if (entry == nullptr || entry->actor == actor || ParentActorOf(entry->actor) == actor ||
                IsPendingDestroyRecord(entry->actor)) {
                continue;
            }

            if (auto pushed = out.TryPushBack(child); !pushed) {
                return pushed;
            }
        }
    }
}

void World::MakeRegisteredChildActor(ObjectHandle component) noexcept {
    // 받은 자식이 부모의 등록보다 먼저 왔다(47.15절).
    if (const ActorRecord* child = FindActorRecord(ChildActorOf(component));
        child != nullptr && child->receivedChild) {
        return;
    }

    auto made = MakeChildActor(component, ChildActorConfigure{});
    // 자식의 hook이 없앤 것은 게임의 뜻이고, 복제하는 자식은 서버에서 온다. 만들지 못해도 부모는
    // 산다(47.4절).
    if (made || made.Error() == ErrorCode::Destroyed || made.Error() == ErrorCode::Unsupported) {
        return;
    }

    LogContextScope context("World", Name());
    Log::Warning(LogWorld,
                 "Child actor component #{Component} could not create its child actor ({Error}); "
                 "its actor lives without it",
                 component.slot, ErrorCodeName(made.Error()));
}

Result<void> World::ReleaseChildActor(ObjectHandle component) noexcept {
    const ObjectHandle child = ChildActorOf(component);
    if (child.IsNull()) {
        return Result<void>::Success();
    }

    // 받은 자식은 서버가 없앤다. 연결도 그대로 둔다(UE DestroyChildActor — 47.15절).
    if (const ActorRecord* record = FindActorRecord(child);
        record != nullptr && record->receivedChild && !hasAuthority_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<ObjectHandle> leaving(allocator_);
    if (auto pushed = leaving.TryPushBack(child); !pushed) {
        return pushed;
    }

    if (auto listed = CollectChildActors(child, true, leaving); !listed) {
        return listed;
    }

    // 거부되면 연결을 그대로 둔다. 끊으면 아무도 없애지 않는 Actor가 남는다.
    auto destroyed = DestroyActor(child);
    if (!destroyed && destroyed.Error() != ErrorCode::Destroyed &&
        destroyed.Error() != ErrorCode::StaleHandle) {
        return destroyed;
    }

    // 스크립트 안이면 그 단계 끝에 없어지므로 연결은 여기서 끊는다.
    if (ComponentRecord* entry = FindComponentRecord(component);
        entry != nullptr && entry->childActor == child) {
        entry->childActor = ObjectHandle{};
    }

    ReleaseChildIdentities(leaving.View());
    return Result<void>::Success();
}

void World::DestroyChildActorOf(ObjectHandle component, EndPlayReason reason) noexcept {
    ComponentRecord* entry = FindComponentRecord(component);
    if (entry == nullptr || entry->childActor.IsNull()) {
        return;
    }

    const ObjectHandle child = entry->childActor;
    if (const ActorRecord* record = FindActorRecord(child);
        record != nullptr && record->receivedChild) {
        DetachReceivedChild(child);
        return;
    }

    entry->childActor = ObjectHandle{};
    (void)DestroyActorFor(child, reason);
}

void World::DestroyChildActorsOf(ObjectHandle actor, EndPlayReason reason) noexcept {
    for (usize index = 0;; ++index) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr || !record->hasChildActors || index >= record->components.Size()) {
            return;
        }

        DestroyChildActorOf(record->components[index], reason);
    }
}

Result<ObjectHandle> World::SpawnReceivedChildActor(ObjectHandle component, TypeId type,
                                                    const SpawnParams& params) noexcept {
    using Out = Result<ObjectHandle>;
    if (hasAuthority_ || params.prepare != nullptr || params.setsTickSettings != nullptr ||
        params.entityGuid != Guid{}) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto at = With<ChildActorComponent>(component, [](ChildActorComponent& value) noexcept {
        return value.WorldTransformOrComponents();
    });
    if (!at) {
        return Out::Failure(at.Error());
    }

    const ComponentRecord* entry = FindComponentRecord(component);
    if (entry == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle owner = entry->actor;
    if (IsPendingDestroyRecord(component) || IsPendingDestroyRecord(owner)) {
        return Out::Failure(ErrorCode::Destroyed);
    }

    // 프레임마다 비우는 목록이다. 연결을 끊을 때 실패하지 않게 미리 늘린다.
    if (!detachedChildren_.TryEnsureCapacity(actors_.Size() + 1)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    SpawnParams spawn = params;
    spawn.transient = true;
    if (spawn.level.IsNull()) {
        spawn.level = FindActorRecord(owner)->level;
    }

    if (!spawn.hasTransform) {
        spawn.transform = at.Value();
        spawn.hasTransform = at.Value().IsValid();
    }

    ChildActorTemplateApply apply(allocator_);
    {
        auto lease = objects_.Types().Acquire(type);
        if (!lease) {
            return Out::Failure(lease.Error());
        }

        auto built = With<ChildActorComponent>(
            component, [this, &apply, &lease](ChildActorComponent& value) noexcept {
                return apply.Build(*this, lease.Value(), value.ChildActorTemplate());
            });
        if (!built) {
            return Out::Failure(built.Error());
        }
    }

    apply.AddTo(spawn);
    // 새 자식이 전의 자식의 ID를 받는다.
    const ObjectHandle previous = ChildActorOf(component);
    if (const ActorRecord* before = FindActorRecord(previous);
        before != nullptr && before->receivedChild) {
        DetachReceivedChild(previous);
    } else if (auto released = ReleaseChildActor(component); !released) {
        return Out::Failure(released.Error());
    }

    auto place = PlaceChildActor(owner, component);
    if (!place) {
        return Out::Failure(place.Error());
    }

    place.Value().received = true;
    auto spawned = SpawnActorPlaced(type, spawn, nullptr, &place.Value());
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle child = spawned.Value();
#if ROCKS_WITH_EDITOR_DATA
    (void)With<Actor>(child, [](Actor& value) noexcept { value.SetListedInOutliner(false); });
#endif
    ActorRecord& record = *FindActorRecord(child);
    record.parentComponent = component;
    record.receivedChild = true;
    record.derivedChild = place.Value().entity != Guid{};
    FindActorRecord(owner)->hasChildActors = true;
    ComponentRecord& maker = *FindComponentRecord(component);
    maker.childActor = child;
    record.childNumber = ++maker.childActorsMade;
    return spawned;
}

void World::DetachReceivedChild(ObjectHandle child) noexcept {
    ActorRecord& record = *FindActorRecord(child);
    // 다시 만들려고 끝내는 부모면 새 컴포넌트가 이어받는다. 그때까지 ID와 표시를 지킨다.
    const bool regenerating = IsEndedForRegeneration(record.parentComponent);
    ForgetChildActor(record);
    record.parentComponent = ObjectHandle{};
    (void)detachedChildren_.TryPushBack(child);
    if (!regenerating || !heldChildren_.TryPushBack(child)) {
        SeparateReceivedChild(child);
    }
}

void World::SeparateReceivedChild(ObjectHandle child) noexcept {
    // 그 자리의 새 자식과 그 자손이 같은 ID를 받을 수 있게 놓는다. 목록을 만들지 못하면 새 자손이
    // 새 ID를 받고 경고한다.
    Array<ObjectHandle> below(allocator_);
    (void)CollectChildActors(child, true, below);
    ReissueChildIdentity(child);
    for (const ObjectHandle descendant : below) {
        ReissueChildIdentity(descendant);
    }

    FindActorRecord(child)->receivedChild = false;
}

void World::RelinkReceivedChild(ObjectHandle child, ObjectHandle component) noexcept {
    const ActorRecord* record = FindActorRecord(child);
    // 새 타입이 ChildActorComponent가 아니면 이을 곳이 없다.
    if (record == nullptr || !record->receivedChild || !record->parentComponent.IsNull() ||
        IsPendingDestroyRecord(child) ||
        !With<ChildActorComponent>(component, [](ChildActorComponent&) noexcept {})) {
        return;
    }

    RelinkChildActor(child, component);
}

void World::SeparateHeldChildren() noexcept {
    for (const ObjectHandle child : heldChildren_) {
        const ActorRecord* record = FindActorRecord(child);
        if (record != nullptr && record->receivedChild && record->parentComponent.IsNull()) {
            SeparateReceivedChild(child);
        }
    }

    heldChildren_.Clear();
}

void World::ShowDetachedChildren() noexcept {
    // 알림이 다른 연결을 끊을 수 있다.
    while (!detachedChildren_.IsEmpty()) {
        const ObjectHandle child = detachedChildren_[detachedChildren_.Size() - 1];
        (void)detachedChildren_.TryRemoveAt(detachedChildren_.Size() - 1);
        if (!IsPendingDestroyRecord(child)) {
            ApplyActorVisibility(child);
        }
    }
}

void World::ForgetChildActor(const ActorRecord& child) noexcept {
    if (child.parentComponent.IsNull()) {
        return;
    }

    ComponentRecord* entry = FindComponentRecord(child.parentComponent);
    if (entry != nullptr && entry->childActor == child.handle) {
        entry->childActor = ObjectHandle{};
    }
}

bool World::CanLinkChildActor(ObjectHandle component) const noexcept {
    const ComponentRecord* entry = FindComponentRecord(component);
    return entry != nullptr && entry->childActor.IsNull() && !IsPendingDestroyRecord(component) &&
           !IsPendingDestroyRecord(entry->actor);
}

void World::RelinkChildActor(ObjectHandle child, ObjectHandle component) noexcept {
    if (!CanLinkChildActor(component)) {
        return;
    }

    ComponentRecord* entry = FindComponentRecord(component);
    entry->childActor = child;
    FindActorRecord(child)->parentComponent = component;
    FindActorRecord(entry->actor)->hasChildActors = true;
#if ROCKS_WITH_EDITOR_DATA
    (void)With<Actor>(child, [](Actor& value) noexcept { value.SetListedInOutliner(false); });
#endif
}

bool World::WaitsForParentStart(const ActorRecord& record) const noexcept {
    if (record.parentComponent.IsNull()) {
        return false;
    }

    const ActorRecord* parent = FindActorRecord(ParentActorOf(record.handle));
    return parent != nullptr && parent->state != ActorState::Playing &&
           parent->state != ActorState::PendingDestroy;
}

void World::StartChildActorOf(ObjectHandle component) noexcept {
    const ObjectHandle child = ChildActorOf(component);
    if (child.IsNull()) {
        return;
    }

    // 꺼졌거나 준비되지 않은 자식은 시작 목록이 부모 뒤에 시작한다.
    const ActorRecord* record = FindActorRecord(child);
    if (record != nullptr && record->state == ActorState::Initialized && record->enabledApplied) {
        (void)StartActor(child);
    }
}

} // namespace rocks
