#include "NetPlacementWriter.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// 배치를 정하는 데 쓰는, 루트의 값이다.
struct RootState {
    ObjectHandle parent{};
    Result<Name> socket = Result<Name>::Success(Name{});
    uint8 absolute = 0;
};

} // namespace

NetPlacementWriter::NetPlacementWriter(World& world, NetServerReplication& replication,
                                       const NetPlacementSource& source) noexcept
    : world_(world), replication_(replication), source_(source), moved_(NetAllocator()),
      recheck_(NetAllocator()), toldUnreachable_(NetAllocator()), toldInvalid_(NetAllocator()),
      toldSocket_(NetAllocator()) {
}

Result<ObjectHandle> NetPlacementWriter::TryCreate(ObjectHandle actor) noexcept {
    using Created = Result<ObjectHandle>;
    auto transform = world_.NewNetObject(actor, ObjectTypeIdOf<NetTransform>());
    if (!transform) {
        return transform;
    }

    if (firstFields_[0] == Guid{}) {
        FindFields(transform.Value());
    }

    // 다음 Update가 실패해도 원점이 나가지 않게 지금 자리를 넣어 둔다.
    if (auto written = Write(actor, NetObjectId{}, transform.Value(), false, false); !written) {
        Drop(actor, transform.Value());
        return Created::Failure(written.Error());
    }

    return transform;
}

void NetPlacementWriter::FindFields(ObjectHandle transform) noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), transform);
    if (!type) {
        return;
    }

    for (const FieldSchema& field : type.Value().Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == StringView("placement")) {
            firstFields_[0] = field.id;
        } else if (name == StringView("velocity")) {
            firstFields_[1] = field.id;
        }
    }
}

Result<void> NetPlacementWriter::TryStart(ObjectHandle actor, ObjectHandle transform) noexcept {
    auto follows = world_.With<NetTransform>(
        transform, [](NetTransform& value) noexcept { return value.Placement().Follows(); });
    if (!follows) {
        return Result<void>::Failure(follows.Error());
    }

    if (!follows.Value()) {
        if (auto limited = SendOnlyFirst(transform, true); !limited) {
            return limited;
        }
    }

    MarkChanged(actor);
    return Result<void>::Success();
}

Result<void> NetPlacementWriter::SendOnlyFirst(ObjectHandle transform, bool first) noexcept {
    return replication_.SetInitialOnlyFields(transform, first ? Span<const Guid>(firstFields_)
                                                              : Span<const Guid>());
}

void NetPlacementWriter::Drop(ObjectHandle actor, ObjectHandle transform) noexcept {
    (void)world_.TrackActorTransform(actor, ActorTransformTracking::None);
    (void)world_.DropNetObject(actor, transform);
    MarkAttachedToActor(actor);
}

void NetPlacementWriter::MarkChanged(ObjectHandle actor) noexcept {
    world_.MarkActorMoved(actor, false);
    MarkAttachedToActor(actor);
}

void NetPlacementWriter::MarkAttachedToActor(ObjectHandle actor) noexcept {
    (void)world_.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            auto parent = world_.With<SceneComponent>(
                component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
            // 같은 Actor의 component 아래에 있는 것은 그 위의 것이 적는다.
            if (parent &&
                (parent.Value().IsNull() || world_.GetOwningActor(parent.Value()) != actor)) {
                // 다른 Actor에 붙은 component는 받는 연결이 바뀌면 가리키는 법도 바뀐다.
                world_.MarkComponentMoved(component);
                world_.MarkAttachedMoved(component);
            }
        }
    });
}

void NetPlacementWriter::Update() noexcept {
    for (const ObjectHandle actor : recheck_) {
        world_.MarkActorMoved(actor, false);
    }

    recheck_.Clear();
    if (!world_.TakeMovedActors(moved_)) {
        return; // 적힌 것은 World에 남아 있다
    }

    for (const MovedActor& moved : moved_) {
        const NetObjectId object = replication_.Find(moved.actor);
        if (object.IsNull()) {
            continue;
        }

        if (!Write(moved.actor, object, TransformOf(object), moved.teleported, false)) {
            world_.MarkActorMoved(moved.actor, moved.teleported);
        }
    }
}

void NetPlacementWriter::WriteLast(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (!object.IsNull()) {
        (void)Write(actor, object, TransformOf(object), world_.TakeActorTeleport(actor), true);
    }
}

ObjectHandle NetPlacementWriter::TransformOf(NetObjectId object) const noexcept {
    // 언제나 있는 첫 기본 부분이다(NetReplicatedTypes::ReadBaseParts).
    const Span<const NetObjectPart> parts = replication_.Parts(object);
    return parts.Size() > 1 ? parts[1].object : ObjectHandle{};
}

Result<void> NetPlacementWriter::Write(ObjectHandle actor, NetObjectId object,
                                       ObjectHandle transform, bool teleported,
                                       bool last) noexcept {
    struct ActorState {
        ObjectHandle root{};
        bool follows = false;
        Vec3d velocity{};
    };
    auto state = world_.With<Actor>(actor, [](Actor& value) noexcept {
        return ActorState{.root = value.RootComponent(),
                          .follows = value.Replication().replicateTransform,
                          .velocity = value.Velocity()};
    });
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    auto known = world_.With<NetTransform>(
        transform, [](NetTransform& value) noexcept { return value.Placement(); });
    if (!known) {
        return Result<void>::Failure(known.Error());
    }

    const NetPlacement& current = known.Value();
    NetPlacement next = current;
    const bool toggled = current.Follows() != state.Value().follows;
    next.follows = toggled ? NetPlacement::NextCount(current.follows) : current.follows;
    next.teleports = teleported ? NetPlacement::NextCount(current.teleports) : current.teleports;
    Transform world;
    bool hasWorld = false;
    if (current.mode == NetPlacementMode::None && !state.Value().follows && IsKeptInPlace(actor)) {
        // 받는 쪽에도 저장된 자리에 있다.
        auto written = world_.With<NetTransform>(
            transform, [&](NetTransform& value) noexcept { value.SetPlacement(next); });
        if (!written) {
            return written;
        }

        return world_.TrackActorTransform(actor, ActorTransformTracking::Own);
    }

    if (auto read = ReadRoot(actor, object, state.Value().root, state.Value().follows, last, next,
                             world, hasWorld);
        !read) {
        return read;
    }

    bool repaired = NetPlacementSource::Repair(next, current);
    // 용접된 동안의 속도는 부모의 것이라 받는 쪽도 부모에서 읽는다. 끝낼 때는 부모가 없을 수 있다.
    Vec3d velocity = next.welded && !last ? Vec3d() : state.Value().velocity;
    if (!velocity.IsFinite()) {
        velocity = Vec3d();
        repaired = true;
    }

    if (repaired && RememberFirst(toldInvalid_, source_.TypeOf(actor))) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Error(LogNetGame,
                   "Actor #{Slot} of {Type} is at a place that is not finite; clients keep its "
                   "last place",
                   actor.slot, type ? NetTypeName(type.Value()) : StringView("an unknown type"));
    }

    // 새 값을 쓰기 전에 부른다. 새 값을 담은 패스에 함께 바뀐다.
    bool limited = false;
    if (toggled && !object.IsNull()) {
        auto changed = SendOnlyFirst(transform, !next.Follows());
        limited = static_cast<bool>(changed);
        if (!limited && !last) {
            return changed;
        }

        // 끝낼 때는 따르는지보다 자리가 중요하다. 받는 쪽은 어차피 놓는다.
        next.follows = limited ? next.follows : current.follows;
    }

    auto written = world_.With<NetTransform>(transform, [&](NetTransform& value) noexcept {
        value.SetPlacement(next);
        value.SetVelocity(velocity);
        if (hasWorld) {
            // 메모리가 없으면 부모가 끝내 오지 않는 연결만 자리를 잃는다.
            (void)value.SetFinalPlace(NetFinalPlace{
                .location = world.translation, .rotation = world.rotation, .scale = world.scale});
        }
    });
    if (!written) {
        if (limited) {
            (void)SendOnlyFirst(transform, !current.Follows());
        }

        return written;
    }

    // 멈추는 순간에는 이동이 없다. 한 번 더 읽어야 0이 나간다.
    if (velocity != Vec3d()) {
        world_.MarkActorMoved(actor, false);
    }

    return Result<void>::Success();
}

bool NetPlacementWriter::IsKeptInPlace(ObjectHandle actor) const noexcept {
    // 위치를 복제하도록 저장된 것은 그사이 껐어도 자리를 보낸다. 옮긴 뒤에 껐을 수 있다. 저장된
    // 구성을 적어 두지 않은 것은 어느 쪽인지 모르므로 보낸다.
    const PlacedNetActor* saved = world_.FindSavedNetActor(actor);
    return saved != nullptr && !saved->replicateTransform;
}

Result<void> NetPlacementWriter::ReadRoot(ObjectHandle actor, NetObjectId object, ObjectHandle root,
                                          bool follows, bool last, NetPlacement& next,
                                          Transform& world, bool& hasWorld) noexcept {
    NetPlacementSource::Clear(next);
    if (root.IsNull()) {
        return world_.TrackActorTransform(actor, ActorTransformTracking::Own);
    }

    auto read = world_.With<SceneComponent>(root, [this](SceneComponent& scene) noexcept {
        return RootState{.parent = scene.Parent(),
                         .socket = source_.NameOf(scene.AttachSocketName()),
                         .absolute = NetPlacementSource::AbsoluteFlags(scene)};
    });
    if (!read) {
        // 없어지는 루트다. 바뀌면 World가 다시 적는다.
        return IsGoneError(read.Error())
                   ? world_.TrackActorTransform(actor, ActorTransformTracking::Own)
                   : Result<void>::Failure(read.Error());
    }

    const ObjectHandle parent = read.Value().parent;
    NetAttachment attachment;
    if (follows && !parent.IsNull()) {
        attachment = FindAttachment(actor, object, parent);
        if (attachment.found && WaitsFor(attachment.parent, actor)) {
            // 다른 쪽이 떨어지면 붙은 값으로 돌아간다. 그때 이 Actor는 바뀌지 않는다.
            attachment.found = false;
            if (auto added = recheck_.TryPushBack(actor); !added) {
                return added;
            }
        }
    }

    if (const Result<Name>& socket = read.Value().socket; attachment.found && !socket) {
        if (socket.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(socket.Error());
        }

        attachment.found = false;
        // 이름 표는 잠시 찬 것일 수 있다.
        if (socket.Error() == ErrorCode::CapacityExceeded) {
            if (auto added = recheck_.TryPushBack(actor); !added) {
                return added;
            }
        }

        if (RememberFirst(toldSocket_, source_.TypeOf(actor))) {
            Log::Error(LogNetGame,
                       "The name of the socket actor #{Slot} is attached to cannot be sent: "
                       "{Error}. Clients see where the actor is, but not attached",
                       actor.slot, ErrorCodeName(socket.Error()));
        }
    }

    // 붙은 채 월드 값으로 보내는 것만 부모의 이동도 본다. 정한 뒤에 월드 자리를 읽어야 다음 이동을
    // 적는다.
    const bool followsParent = !parent.IsNull() && !attachment.found;
    if (auto tracked =
            world_.TrackActorTransform(actor, followsParent ? ActorTransformTracking::WithParent
                                                            : ActorTransformTracking::Own);
        !tracked) {
        return tracked;
    }

    hasWorld = last && attachment.found;
    auto placed = world_.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        if (!attachment.found || hasWorld) {
            world = scene.WorldTransformOrComponents();
        }

        return attachment.found ? scene.AttachedTransform() : world;
    });
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    hasWorld = hasWorld && world.IsValid();
    next.mode = attachment.found ? NetPlacementMode::Attached : NetPlacementMode::World;
    NetPlacementSource::SetTransform(next, placed.Value());
    next.absolute = read.Value().absolute;
    if (attachment.found) {
        NetPlacementSource::Attach(next, attachment, parent, read.Value().socket.Value());
        auto welded = world_.With<PrimitiveComponent>(
            root, [](PrimitiveComponent& body) noexcept { return body.IsWelded(); });
        next.welded = welded && welded.Value();
    }

    return Result<void>::Success();
}

bool NetPlacementWriter::WaitsFor(ObjectHandle parent, ObjectHandle actor) noexcept {
    // 고리가 되는 것은 쓰지 않으므로 쓴 배치를 따라가면 반드시 끝난다.
    while (!parent.IsNull() && parent != actor) {
        auto next = world_.With<NetTransform>(
            TransformOf(replication_.Find(parent)), [](NetTransform& value) noexcept {
                const NetPlacement placement = value.Placement();
                return placement.mode == NetPlacementMode::Attached ? placement.parent.Handle()
                                                                    : ObjectHandle{};
            });
        parent = next ? next.Value() : ObjectHandle{};
    }

    return parent == actor;
}

NetAttachment NetPlacementWriter::FindAttachment(ObjectHandle actor, NetObjectId object,
                                                 ObjectHandle component) noexcept {
    // 자기 Actor의 다른 component에 붙은 루트는 월드 값으로 보낸다. 받는 쪽은 자기를 기다릴 수
    // 없다.
    if (world_.GetOwningActor(component) == actor) {
        return NetAttachment{.parent = actor};
    }

    const NetAttachment result = source_.Find(object, component);
    if (result.unnamed && RememberFirst(toldUnreachable_, source_.TypeOf(result.parent))) {
        ObjectRegistry& objects = world_.Objects();
        auto type = objects.AcquireType(world_.Access(), result.parent);
        auto attached = objects.AcquireType(world_.Access(), component);
        Log::Warning(LogNetGame,
                     "An actor is attached to a {Component} of {Type} that clients do not have. "
                     "It is sent in world space every time the parent moves. Replicate that "
                     "component, or attach to one the class declares",
                     attached ? NetTypeName(attached.Value()) : StringView("component"),
                     type ? NetTypeName(type.Value()) : StringView("an unknown type"));
    }

    return result;
}

} // namespace rocks::net
