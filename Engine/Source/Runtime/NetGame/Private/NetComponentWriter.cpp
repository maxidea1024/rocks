#include "NetComponentWriter.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// child를 먼저, parent를 나중에 적용한다. 나타낼 수 없는 일그러짐은 버린다.
Transform ComposeTransforms(const Transform& child, const Transform& parent) noexcept {
    auto exact = Transform::TryMultiply(child, parent);
    return exact ? exact.Value()
                 : Transform3d::MultiplyDiscardShear(child.ToTransform3d(), parent.ToTransform3d())
                       .ToTransform();
}

// 부모를 따르지 않는 성분은 자기 값 그대로다.
void KeepAbsolute(Transform& place, const Transform& own, uint8 absolute) noexcept {
    if ((absolute & NetPlacement::AbsoluteLocation) != 0) {
        place.translation = own.translation;
    }

    if ((absolute & NetPlacement::AbsoluteRotation) != 0) {
        place.rotation = own.rotation;
    }

    if ((absolute & NetPlacement::AbsoluteScale) != 0) {
        place.scale = own.scale;
    }
}

// parent에서 본 place다. 오류: 나눌 수 없다(크기 0, 일그러짐).
Result<Transform> RelativeTo(const Transform& place, const Transform& parent) noexcept {
    auto inverse = parent.ToMatrix().TryInverse();
    return inverse ? Transform::TryFromMatrix(place.ToMatrix() * inverse.Value())
                   : Result<Transform>::Failure(inverse.Error());
}

} // namespace

NetComponentWriter::NetComponentWriter(World& world, NetServerReplication& replication,
                                       const NetPlacementSource& source) noexcept
    : world_(world), replication_(replication), source_(source), states_(NetAllocator()),
      moved_(NetAllocator()), recheck_(NetAllocator()), toldUnnamed_(NetAllocator()),
      toldInvalid_(NetAllocator()), toldSocket_(NetAllocator()) {
}

ObjectHandle NetComponentWriter::StateOf(ObjectHandle component) const noexcept {
    const ObjectHandle* state = states_.Find(component);
    return state != nullptr ? *state : ObjectHandle{};
}

Result<void> NetComponentWriter::TryAdd(ObjectHandle actor, NetObjectId object,
                                        ObjectHandle component, uint32 declared,
                                        const NetValueContext& context) noexcept {
    if (states_.Count() >= purgeAt_) {
        Purge();
    }

    auto made = world_.NewNetObject(actor, ObjectTypeIdOf<NetComponentState>());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const Target target{
        .actor = actor, .object = object, .component = component, .state = made.Value()};
    if (placementField_ == Guid{}) {
        FindFields(target.state);
    }

    // 다음 Update가 실패해도 원점이 나가지 않게 지금 값을 넣어 둔다.
    auto done =
        world_.With<NetComponentState>(target.state, [&](NetComponentState& state) noexcept {
            state.SetTarget(component, declared);
        });
    if (done) {
        done = Write(target, false, false);
    }

    if (done) {
        auto kept = states_.InsertOrAssign(component, target.state);
        done = kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
    }

    bool added = false;
    if (done) {
        done = replication_.AddSubobject(object, target.state, context);
        added = static_cast<bool>(done);
    }

    if (done) {
        auto follows =
            world_.With<NetComponentState>(target.state, [](NetComponentState& state) noexcept {
                return state.Placement().Follows();
            });
        done = !follows          ? Result<void>::Failure(follows.Error())
               : follows.Value() ? Result<void>::Success()
                                 : SendOnlyFirst(target.state, true);
    }

    if (!done) {
        if (added) {
            (void)replication_.RemoveSubobject(target.state);
        }

        (void)world_.DropNetObject(actor, target.state);
        Forget(component);
        return done;
    }

    MarkChanged(component);
    return done;
}

void NetComponentWriter::FindFields(ObjectHandle state) noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), state);
    if (!type) {
        return;
    }

    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("placement")) {
            placementField_ = field.id;
        }
    }
}

Result<void> NetComponentWriter::SendOnlyFirst(ObjectHandle state, bool first) noexcept {
    return replication_.SetInitialOnlyFields(state, first ? Span<const Guid>(&placementField_, 1)
                                                          : Span<const Guid>());
}

void NetComponentWriter::Forget(ObjectHandle component) noexcept {
    (void)states_.Erase(component);
    (void)world_.TrackComponentTransform(component, ComponentTransformTracking::None);
}

void NetComponentWriter::Purge() noexcept {
    (void)states_.EraseIf([this](const ObjectHandle& component, const ObjectHandle&) noexcept {
        return !world_.GetComponentState(component);
    });
    purgeAt_ = math::Max(usize{64}, states_.Count() * 2);
}

void NetComponentWriter::Remove(ObjectHandle component) noexcept {
    const ObjectHandle state = StateOf(component);
    if (state.IsNull()) {
        return;
    }

    (void)replication_.RemoveSubobject(state);
    if (auto actor = world_.Objects().GetOuter(world_.Access(), state); actor) {
        (void)world_.DropNetObject(actor.Value(), state);
    }

    Forget(component);
}

void NetComponentWriter::Collect(NetObjectId object, NetComponentStates& states) noexcept {
    states.count = 0;
    for (const NetObjectPart& part : replication_.Parts(object)) {
        // 상태 객체는 언제나 실행 중에 더한 부분이다.
        if (part.serial != 0 &&
            world_.With<NetComponentState>(part.object, [](NetComponentState&) noexcept {})) {
            states.items[states.count++] = part.object;
        }
    }
}

void NetComponentWriter::Drop(ObjectHandle actor, const NetComponentStates& states) noexcept {
    for (const ObjectHandle state : states.View()) {
        auto component = world_.With<NetComponentState>(
            state, [](NetComponentState& value) noexcept { return value.Target(); });
        if (component) {
            Forget(component.Value());
        }

        (void)world_.DropNetObject(actor, state);
    }
}

void NetComponentWriter::Update() noexcept {
    for (const ObjectHandle component : recheck_) {
        world_.MarkComponentMoved(component);
    }

    recheck_.Clear();
    if (!world_.TakeMovedComponents(moved_)) {
        return; // 적힌 것은 World에 남아 있다
    }

    for (const MovedComponent& moved : moved_) {
        const Target target{.actor = moved.actor,
                            .object = replication_.Find(moved.actor),
                            .component = moved.component,
                            .state = StateOf(moved.component)};
        if (target.object.IsNull() || target.state.IsNull()) {
            continue;
        }

        if (!Write(target, moved.teleported, true)) {
            world_.MarkComponentMoved(moved.component, moved.teleported);
        }
    }
}

void NetComponentWriter::WriteLast(ObjectHandle actor, NetObjectId object,
                                   const NetComponentStates& states) noexcept {
    for (const ObjectHandle state : states.View()) {
        auto component = world_.With<NetComponentState>(
            state, [](NetComponentState& value) noexcept { return value.Target(); });
        if (component) {
            const Target target{
                .actor = actor, .object = object, .component = component.Value(), .state = state};
            (void)Write(target, world_.TakeComponentTeleport(target.component), true, true);
        }
    }
}

Result<void> NetComponentWriter::Write(const Target& target, bool teleported, bool settled,
                                       bool last) noexcept {
    auto shown = world_.With<Component>(target.component, [](Component& value) noexcept {
        return NetComponentShown{.enabled = value.IsEnabled()};
    });
    auto known = world_.With<NetComponentState>(
        target.state, [](NetComponentState& state) noexcept { return state.Placement(); });
    if (!shown || !known) {
        return Result<void>::Failure(shown ? known.Error() : shown.Error());
    }

    bool follows = true;
    auto scene = world_.With<SceneComponent>(target.component, [&](SceneComponent& value) noexcept {
        shown.Value().visible = value.GetVisibleFlag();
        shown.Value().hiddenInGame = value.IsHiddenInGame();
        follows = value.ReplicatesTransform();
    });
    if (!scene && scene.Error() != ErrorCode::TypeMismatch) {
        return scene;
    }

    const NetPlacement& current = known.Value();
    NetPlacement next = current;
    const bool toggled = current.Follows() != follows;
    next.follows = toggled ? NetPlacement::NextCount(current.follows) : current.follows;
    next.teleports = teleported ? NetPlacement::NextCount(current.teleports) : current.teleports;
    NetPlacementSource::Clear(next);
    auto read =
        scene ? ReadPlace(target, follows, settled, next)
              : world_.TrackComponentTransform(target.component, ComponentTransformTracking::State);
    if (!read) {
        return read;
    }

    if (NetPlacementSource::Repair(next, current) &&
        RememberFirst(toldInvalid_, source_.TypeOf(target.component))) {
        auto type = world_.Objects().AcquireType(world_.Access(), target.component);
        Log::Error(LogNetGame,
                   "A {Type} of actor #{Slot} is at a place that is not finite; clients keep its "
                   "last place",
                   type ? NetTypeName(type.Value()) : StringView("component"), target.actor.slot);
    }

    // 새 값을 쓰기 전에 부른다. 새 값을 담은 패스에 함께 바뀐다. 더하는 중이면 더한 뒤에 한다.
    bool limited = false;
    if (toggled && settled) {
        auto changed = SendOnlyFirst(target.state, !next.Follows());
        limited = static_cast<bool>(changed);
        if (!limited && !last) {
            return changed;
        }

        // 끝낼 때는 따르는지보다 자리와 보임이 중요하다. 받는 쪽은 어차피 놓는다.
        next.follows = limited ? next.follows : current.follows;
    }

    auto written =
        world_.With<NetComponentState>(target.state, [&](NetComponentState& state) noexcept {
            state.SetPlacement(next);
            state.SetShown(shown.Value());
        });
    if (!written && limited) {
        (void)SendOnlyFirst(target.state, !current.Follows());
    }

    return written;
}

Result<NetComponentWriter::Link>
NetComponentWriter::ReadLink(ObjectHandle component) const noexcept {
    return world_.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return Link{.parent = scene.Parent(),
                    .attached = scene.AttachedTransform(),
                    .absolute = NetPlacementSource::AbsoluteFlags(scene)};
    });
}

Transform NetComponentWriter::SocketOf(ObjectHandle link, ObjectHandle parent,
                                       TransformSpace space) const noexcept {
    Transform result;
    (void)world_.With<SceneComponent>(link, [&](SceneComponent& child) noexcept {
        (void)world_.With<SceneComponent>(parent, [&](SceneComponent& scene) noexcept {
            const StringView socket = child.AttachSocketName();
            if (space == TransformSpace::World) {
                result = scene.WorldTransformOfAttached(ReceivedPlacement{.socket = socket});
            } else if (auto local = scene.GetSocketTransform(socket, space); local) {
                result = local.Value();
            }
        });
    });
    return result;
}

Result<bool> NetComponentWriter::FindSocket(const Target& target, ObjectHandle link,
                                            Name& name) noexcept {
    using Found = Result<bool>;
    auto named = world_.With<SceneComponent>(link, [&](SceneComponent& scene) noexcept {
        auto known = source_.NameOf(scene.AttachSocketName());
        name = known ? known.Value() : Name{};
        return known ? ErrorCode::None : known.Error();
    });
    const ErrorCode error = named ? named.Value() : named.Error();
    if (error == ErrorCode::None) {
        return Found::Success(true);
    }

    if (error == ErrorCode::OutOfMemory) {
        return Found::Failure(error);
    }

    // 이름 표는 잠시 찬 것일 수 있다.
    if (error == ErrorCode::CapacityExceeded) {
        if (auto added = recheck_.TryPushBack(target.component); !added) {
            return Found::Failure(added.Error());
        }
    }

    if (RememberFirst(toldSocket_, source_.TypeOf(target.component))) {
        auto type = world_.Objects().AcquireType(world_.Access(), target.component);
        Log::Error(LogNetGame,
                   "The name of the socket a {Type} of actor #{Slot} is attached to cannot be "
                   "sent: {Error}. Clients see where it is, but not attached to that socket",
                   type ? NetTypeName(type.Value()) : StringView("component"), target.actor.slot,
                   ErrorCodeName(error));
    }

    return Found::Success(false);
}

Result<void> NetComponentWriter::ReadPlace(const Target& target, bool follows, bool settled,
                                           NetPlacement& next) noexcept {
    const ObjectHandle component = target.component;
    auto root = world_.With<Actor>(target.actor,
                                   [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (root.Value() == component) {
        return world_.TrackComponentTransform(component, ComponentTransformTracking::State);
    }

    auto own = ReadLink(component);
    if (!own) {
        return Result<void>::Failure(own.Error());
    }

    // 부모 쪽으로 가며 클라이언트가 아는 것을 찾는다. link는 at 바로 아래의 것이고, place는 at의
    // socket에서 본 component의 자리다.
    ObjectHandle link = component;
    ObjectHandle at = own.Value().parent;
    Transform place = own.Value().attached;
    bool simple = true; // 사이의 것이 모두 부모를 따른다
    while (!at.IsNull()) {
        const bool mine = world_.GetOwningActor(at) == target.actor;
        // 끈 것은 받는 쪽이 기다릴 것이 없어야 한다.
        const NetAttachment attachment = mine      ? source_.FindOwn(target.object, at)
                                         : follows ? source_.Find(target.object, at)
                                                   : NetAttachment{};
        if (settled && attachment.unnamed && link == component) {
            WarnUnnamed(component, at);
        }

        Name socket;
        bool usable = attachment.found;
        if (usable) {
            auto named = FindSocket(target, link, socket);
            if (!named) {
                return Result<void>::Failure(named.Error());
            }

            usable = named.Value();
        }

        if (usable && !simple) {
            auto world = world_.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
                return scene.WorldTransformOrComponents();
            });
            auto relative =
                world ? RelativeTo(world.Value(), SocketOf(link, at, TransformSpace::World))
                      : Result<Transform>::Failure(world.Error());
            usable = static_cast<bool>(relative);
            if (usable) {
                place = relative.Value();
                KeepAbsolute(place, own.Value().attached, own.Value().absolute);
            }
        }

        if (usable) {
            NetPlacementSource::Attach(next, attachment, at, socket);
            break;
        }

        auto above = ReadLink(at);
        if (!above) {
            return Result<void>::Failure(above.Error());
        }

        place = ComposeTransforms(
            ComposeTransforms(place, SocketOf(link, at, TransformSpace::Component)),
            above.Value().attached);
        KeepAbsolute(place, own.Value().attached, own.Value().absolute);
        simple = simple && above.Value().absolute == 0;
        link = at;
        at = above.Value().parent;
    }

    const bool attached = next.mode == NetPlacementMode::Attached;
    // 바로 위의 것에 붙은 값과 부모가 없는 월드 값만 부모의 이동을 보지 않는다.
    const bool followsParent = !own.Value().parent.IsNull() && (!attached || link != component);
    if (auto tracked = world_.TrackComponentTransform(
            component, followsParent ? ComponentTransformTracking::WithParent
                                     : ComponentTransformTracking::Own);
        !tracked) {
        return tracked;
    }

    // 정한 뒤에 월드 자리를 읽어야 부모의 다음 이동을 적는다.
    auto world = world_.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return scene.WorldTransformOrComponents();
    });
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    NetPlacementSource::SetTransform(next, attached ? place : world.Value());
    next.absolute = own.Value().absolute;
    if (attached) {
        auto welded = world_.With<PrimitiveComponent>(
            component, [](PrimitiveComponent& body) noexcept { return body.IsWelded(); });
        next.welded = welded && welded.Value();
    } else {
        next.mode = NetPlacementMode::World;
    }

    return Result<void>::Success();
}

void NetComponentWriter::WarnUnnamed(ObjectHandle component, ObjectHandle parent) noexcept {
    if (!RememberFirst(toldUnnamed_, source_.TypeOf(component))) {
        return;
    }

    ObjectRegistry& objects = world_.Objects();
    auto type = objects.AcquireType(world_.Access(), component);
    auto attached = objects.AcquireType(world_.Access(), parent);
    Log::Warning(LogNetGame,
                 "A replicated {Type} is attached to a {Component} that clients do not have. They "
                 "attach it to the nearest component they know, and it is sent again whenever the "
                 "one between moves. Call SetReplicated on that component, or let the class "
                 "declare it",
                 type ? NetTypeName(type.Value()) : StringView("component"),
                 attached ? NetTypeName(attached.Value()) : StringView("component"));
}

} // namespace rocks::net
