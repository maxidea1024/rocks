#include "NetWorldReceiver.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <NetGame/NetTransform.generated.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/ActorPlacement.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 받은 배치로 Actor를 옮기는 부분이다(Docs/Design/GameNetworking 6.31–6.33절). 옮기는 동안 게임
// 코드가 돌 수 있다. 그 코드는 received_를 바꾸지 못한다. 바꾸는 것은 NetObjectHost의 함수뿐이고
// NetClientReplication이 하나씩만 부른다.
namespace rocks::net {
namespace {

// 이보다 멀면 이어진 이동으로 보지 않는다: 고정 거리(cm) + 지금까지의 속도로 가는 시간(s).
constexpr double JumpDistance = 200.0;
constexpr double JumpSeconds = 0.25;
// 멈췄다가 다시 움직인 것을 느린 이동으로 어림하지 않게 한다.
constexpr double MaxSampleSeconds = 0.1;

ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

void DetachInPlace(World& world, ObjectHandle component) noexcept {
    (void)world.With<SceneComponent>(component,
                                     [](SceneComponent& scene) noexcept { scene.DetachInPlace(); });
}

// component에서 위로 가며 만나는 Actor마다 visit(actor, link, parent)를 부른다. link는 그 Actor의
// component 가운데 밖에 붙은 것이고 parent가 붙은 곳이다(없으면 null). self를 만나면 부르지 않고
// 참을 돌려준다.
template <class Visitor>
bool ClimbToActor(World& world, ObjectHandle component, ObjectHandle self,
                  Visitor&& visit) noexcept {
    while (!component.IsNull()) {
        const ObjectHandle actor = world.GetOwningActor(component);
        if (actor == self) {
            return true;
        }

        ObjectHandle link = component;
        ObjectHandle parent = ParentOf(world, link);
        while (!parent.IsNull() && world.GetOwningActor(parent) == actor) {
            link = parent;
            parent = ParentOf(world, link);
        }

        visit(actor, link, parent);
        component = parent;
    }

    return false;
}

bool IsUnder(World& world, ObjectHandle component, ObjectHandle actor) noexcept {
    return ClimbToActor(world, component, actor,
                        [](ObjectHandle, ObjectHandle, ObjectHandle) noexcept {});
}

// 받은 socket 이름의 문자열을 쥔다.
class SocketText {
public:
    SocketText(World& world, Name socket) noexcept {
        NamePool* names = world.Objects().Names();
        if (socket == Name{} || names == nullptr) {
            return;
        }

        if (auto lease = names->Acquire(socket); lease) {
            lease_ = Move(lease.Value());
            hasLease_ = true;
        }
    }

    StringView View() const noexcept {
        return hasLease_ ? lease_.View() : StringView();
    }

private:
    NameLease lease_;
    bool hasLease_ = false;
};

ReceivedPlacement ToReceived(const NetPlacement& placement, ObjectHandle parent,
                             StringView socket) noexcept {
    ReceivedPlacement result;
    result.parent = parent;
    result.socket = socket;
    result.transform.translation = placement.location;
    result.transform.rotation = placement.rotation;
    result.transform.scale = placement.scale;
    result.absoluteLocation = (placement.absolute & NetPlacement::AbsoluteLocation) != 0;
    result.absoluteRotation = (placement.absolute & NetPlacement::AbsoluteRotation) != 0;
    result.absoluteScale = (placement.absolute & NetPlacement::AbsoluteScale) != 0;
    result.welded = placement.welded;
    return result;
}

// placement대로 놓았을 때의 월드 자리다.
Result<Transform> WorldOf(World& world, const ReceivedPlacement& placement) noexcept {
    if (placement.parent.IsNull()) {
        return Result<Transform>::Success(placement.transform);
    }

    return world.With<SceneComponent>(placement.parent, [&](SceneComponent& parent) noexcept {
        return parent.WorldTransformOfAttached(placement);
    });
}

double SpeedOf(const Vec3d& velocity) noexcept {
    return velocity.IsFinite() ? velocity.Length() : 0.0;
}

} // namespace

bool NetWorldReceiver::ReadPlacement(const Received& entry, ReceivedState& out) const noexcept {
    auto read = world_.With<NetTransform>(entry.transform, [&](NetTransform& value) noexcept {
        out.placement = value.Placement();
        out.velocity = value.Velocity();
        const NetFinalPlace* place = value.FinalPlace();
        if (entry.usesFinalPlace && place != nullptr) {
            out.placement.ClearParent();
            out.placement.mode = NetPlacementMode::World;
            out.placement.location = place->location;
            out.placement.rotation = place->rotation;
            out.placement.scale = place->scale;
        }
    });
    return static_cast<bool>(read);
}

NetWorldReceiver::Destination
NetWorldReceiver::FindDestination(NetObjectId id, const NetPlacement& placement) const noexcept {
    Destination to;
    if (placement.mode != NetPlacementMode::Attached) {
        return to;
    }

    const ObjectHandle parent = placement.parent.Handle();
    auto state = world_.GetActorState(parent);
    to.ready = state && state.Value() != ActorState::Constructed &&
               state.Value() != ActorState::PendingDestroy;
    to.blocker = Find(parent);
    if (!state) {
        return to;
    }

    // Root가 아니면 가리킨 component다. 아직 오지 않았으면 여기서 끝난다.
    ObjectHandle named;
    if (placement.target == NetPlacementTarget::Part) {
        named = placement.part.Handle();
        if (named.IsNull() && !replication_->IsPlacementPartLost(id)) {
            to.ready = false;
            return to;
        }
    } else if (placement.target == NetPlacementTarget::Declared) {
        DeclaredSubobjectValue declared[MaxClassSubobjects];
        auto count = world_.Objects().ReadDeclaredSubobjects(world_.Access(), parent, declared);
        named = count && placement.declared < count.Value() ? declared[placement.declared].object
                                                            : ObjectHandle{};
    }

    if (placement.target != NetPlacementTarget::Root) {
        auto part = world_.GetComponentState(named);
        const bool scene =
            part &&
            static_cast<bool>(world_.With<SceneComponent>(named, [](SceneComponent&) noexcept {}));
        // 없어지는 부모의 것은 그대로 가리킨다. 거기에 바르게 붙어 있던 것을 떼지 않는다.
        if (scene && (part.Value() != ComponentState::PendingDestroy || !to.ready)) {
            to.component = named;
            to.ready = to.ready && part.Value() != ComponentState::Constructed;
            return to;
        }
    }

    // 이쪽에 없는 component는 기다려도 오지 않는다. 부모의 루트로 대신한다.
    to.component = RootOf(world_, parent);
    to.lost = to.ready && (placement.target != NetPlacementTarget::Root || to.component.IsNull());
    return to;
}

NetWorldReceiver::CycleLink NetWorldReceiver::InspectCycle(ObjectHandle component,
                                                           ObjectHandle self) const noexcept {
    CycleLink result;
    const auto visit = [&](ObjectHandle actor, ObjectHandle link, ObjectHandle parent) noexcept {
        if (parent.IsNull() || !result.loose.IsNull()) {
            return;
        }

        const Received* entry = received_.Find(actor);
        ReceivedState state;
        const bool placed = entry != nullptr && !entry->releasing && ReadPlacement(*entry, state) &&
                            state.placement.Follows() &&
                            state.placement.mode != NetPlacementMode::None &&
                            link == RootOf(world_, actor);
        if (!placed) {
            result.loose = link;
        } else if (result.misplaced.IsNull() &&
                   FindDestination(entry->id, state.placement).component != parent) {
            result.misplaced = entry->id;
        }
    };
    (void)ClimbToActor(world_, component, self, visit);
    return result;
}

NetPlacementAnswer NetWorldReceiver::PlacementOf(NetObjectId id, ObjectHandle root) const noexcept {
    const Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return NetPlacementAnswer{};
    }

    const Destination to = FindDestination(id, state.placement);
    if (!to.ready) {
        return NetPlacementAnswer{.state = NetPlacementState::Missing, .blocker = to.blocker};
    }

    NetObjectId pending;
    const bool cycle = ClimbToActor(
        world_, to.component, root, [&](ObjectHandle actor, ObjectHandle, ObjectHandle) noexcept {
            const NetObjectId other = pending.IsNull() ? Find(actor) : NetObjectId{};
            if (!other.IsNull() && replication_->IsPlacePending(other)) {
                pending = other;
            }
        });
    if (cycle) {
        const CycleLink link = InspectCycle(to.component, root);
        // 서버가 정하지 않은 것이 사이에 있으면 Place가 그것을 뗀다. 값이 다시 오지 않으므로
        // 기다릴 수 없다.
        return link.loose.IsNull() ? NetPlacementAnswer{.state = NetPlacementState::Cycle,
                                                        .blocker = link.misplaced}
                                   : NetPlacementAnswer{};
    }

    return pending.IsNull()
               ? NetPlacementAnswer{}
               : NetPlacementAnswer{.state = NetPlacementState::Behind, .blocker = pending};
}

void NetWorldReceiver::PrepareSpawn(NetObjectId id, ObjectHandle root) noexcept {
    Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return;
    }

    const NetPlacement& placement = state.placement;
    if (placement.Follows()) {
        (void)world_.SetActorMovedByServer(root, true);
    }

    if (placement.mode == NetPlacementMode::None) {
        entry->follows = placement.follows;
        return;
    }

    const Destination to = FindDestination(id, placement);
    if (!to.ready || (to.lost && to.component.IsNull())) {
        return; // 아는 자리가 없다. Place가 알린다
    }

    const SocketText socket(world_, to.lost ? Name{} : placement.socket);
    auto place = WorldOf(world_, ToReceived(placement, to.component, socket.View()));
    if (place && world_.SetSpawnTransform(root, place.Value())) {
        entry->follows = placement.follows;
    }
}

bool NetWorldReceiver::Place(NetObjectId id, ObjectHandle root) noexcept {
    Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return true;
    }

    const NetPlacement& placement = state.placement;
    const bool follows = placement.Follows();
    if (!follows && entry->follows == placement.follows) {
        // 이쪽이 옮기는 객체다. 처음 자리는 끝내기 전에 정했고 처음 속도만 준다.
        if (!entry->placed) {
            entry->placed = true;
            world_.SetReceivedVelocity(root, state.velocity);
        }

        return true;
    }

    // 서버가 옮기는 것으로 바꾸면 body의 속도가 없어지므로 먼저 읽는다.
    auto moving = world_.With<Actor>(root, [](Actor& value) noexcept { return value.Velocity(); });
    const double speed = math::Max(moving ? SpeedOf(moving.Value()) : 0.0, SpeedOf(state.velocity));
    if (follows) {
        (void)world_.SetActorMovedByServer(root, true);
    }

    if (placement.mode != NetPlacementMode::None && !MoveRoot(id, root, *entry, placement, speed)) {
        return false;
    }

    entry->placed = true;
    entry->follows = placement.follows;
    entry->teleports = placement.teleports;
    if (!follows) {
        (void)world_.SetActorMovedByServer(root, false);
    }

    world_.SetReceivedVelocity(root, state.velocity);
    return true;
}

bool NetWorldReceiver::MoveRoot(NetObjectId id, ObjectHandle actor, Received& entry,
                                const NetPlacement& placement, double speed) noexcept {
    Destination to = FindDestination(id, placement);
    if (to.ready && IsUnder(world_, to.component, actor)) {
        const ObjectHandle loose = InspectCycle(to.component, actor).loose;
        if (loose.IsNull()) {
            return false;
        }

        // 떼는 통지를 받은 코드가 붙을 곳을 바꿨을 수 있다.
        DetachInPlace(world_, loose);
        to = FindDestination(id, placement);
        if (IsUnder(world_, to.component, actor)) {
            return false;
        }
    }

    if (!to.ready) {
        return false;
    }

    const ObjectHandle root = RootOf(world_, actor);
    if (root.IsNull()) {
        return true; // 루트가 생기면 다시 온다(World::TakeRerootedActors)
    }

    if (to.lost) {
        ReportLostTarget(actor, placement.parent.Handle());
        if (to.component.IsNull()) {
            DetachInPlace(world_, root);
            return true;
        }
    }

    const SocketText socket(world_, to.lost ? Name{} : placement.socket);
    CheckSocket(actor, to.component, socket.View());
    ReceivedPlacement next = ToReceived(placement, to.component, socket.View());
    auto target = WorldOf(world_, next);
    auto before = LocationOf(root);
    if (!target || !before) {
        return false;
    }

    const bool sameRoot = entry.placed && entry.root == root;
    const bool counted = !sameRoot || entry.teleports != placement.teleports;
    const double reach = JumpDistance + JumpSeconds * math::Max(speed, entry.speed);
    next.teleport = counted || (target.Value().translation - before.Value()).Length() > reach;
    const auto apply = [&next](SceneComponent& scene) noexcept {
        return scene.ApplyReceivedPlacement(next);
    };
    if (auto applied = world_.With<SceneComponent>(root, apply); !applied) {
        // 통지를 받은 코드가 붙을 곳을 이 Actor 아래에 두었거나 없앴으면 다시 정한다.
        if (IsTransientError(applied.Error()) || IsGoneError(applied.Error()) ||
            IsUnder(world_, to.component, actor)) {
            return false;
        }

        ReportUnplaced(actor, applied.Error());
        next = ReceivedPlacement{.transform = target.Value(), .teleport = next.teleport};
        if (auto freed = world_.With<SceneComponent>(root, apply);
            !freed && IsTransientError(freed.Error())) {
            return false;
        }
    }

    if (auto after = LocationOf(root); after) {
        NoteSample(entry, root, next.parent, after.Value(), counted);
    }

    return true;
}

Result<Vec3d> NetWorldReceiver::LocationOf(ObjectHandle component) const noexcept {
    return world_.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
}

void NetWorldReceiver::NoteSample(Received& entry, ObjectHandle root, ObjectHandle parent,
                                  const Vec3d& location, bool restarts) noexcept {
    const uint32 tick = replication_->LastServerTick();
    if (restarts || entry.parent != parent) {
        entry.speed = 0.0;
    } else if (tick != entry.tick) {
        // 받은 시각이 아니라 서버의 시각으로 나눈다. 한꺼번에 온 패킷은 받은 시각이 같다.
        const double step = world_.Clock().Policy().fixedStepSeconds;
        const double seconds = math::Min((tick - entry.tick) * step, MaxSampleSeconds);
        entry.speed = SpeedOf((location - entry.location) / seconds);
    }

    entry.root = root;
    entry.parent = parent;
    entry.location = location;
    entry.tick = tick;
}

bool NetWorldReceiver::Hold(NetObjectId id, ObjectHandle root) noexcept {
    const Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return false;
    }

    // 바꾸지 않으면 이쪽이 옮기던 것이 기다리는 동안 계속 떨어진다.
    if (state.placement.Follows()) {
        (void)world_.SetActorMovedByServer(root, true);
    }

    const ObjectHandle component = RootOf(world_, root);
    const ObjectHandle parent = ParentOf(world_, component);
    if (state.placement.mode != NetPlacementMode::Attached || parent.IsNull()) {
        return false;
    }

    const Destination to = FindDestination(id, state.placement);
    const SocketText socket(world_, to.lost ? Name{} : state.placement.socket);
    auto same = world_.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return to.component == parent && scene.AttachSocketName() == socket.View();
    });
    if (!same || same.Value()) {
        return false;
    }

    DetachInPlace(world_, component);
    return true;
}

bool NetWorldReceiver::UseFinalPlace(NetObjectId, ObjectHandle root) noexcept {
    Received* entry = received_.Find(root);
    if (entry == nullptr) {
        return false;
    }

    auto known = world_.With<NetTransform>(entry->transform, [](NetTransform& value) noexcept {
        return value.FinalPlace() != nullptr;
    });
    entry->usesFinalPlace = known && known.Value();
    return entry->usesFinalPlace;
}

// partPlacementType을 정하지 않으므로 아래 셋은 오지 않는다. component의 배치는 NW6d5d3에서 한다.
NetPartsPlaced NetWorldReceiver::PlaceParts(NetObjectId, ObjectHandle,
                                            const NetFieldMask& parts) noexcept {
    ROCKS_ASSERT(false);
    return NetPartsPlaced{.done = parts};
}

NetPlacementAnswer NetWorldReceiver::PartPlacementOf(NetObjectId, ObjectHandle,
                                                     ObjectHandle) const noexcept {
    ROCKS_ASSERT(false);
    return NetPlacementAnswer{};
}

bool NetWorldReceiver::HoldParts(NetObjectId, ObjectHandle, const NetFieldMask&) noexcept {
    ROCKS_ASSERT(false);
    return false;
}

void NetWorldReceiver::RequestRerooted() noexcept {
    if (!world_.TakeRerootedActors(rerooted_)) {
        return; // 적힌 것은 World에 남아 있다
    }

    const auto request = [this](ObjectHandle actor) noexcept {
        if (const NetObjectId id = Find(actor); !id.IsNull()) {
            replication_->RequestPlace(id);
        }
    };
    for (const ObjectHandle actor : rerooted_) {
        request(actor);
        // 부모의 루트에 붙은 것은 새 루트로 옮겨 간다.
        (void)world_.With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                (void)world_.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
                    for (const ObjectHandle child : scene.Children()) {
                        if (const ObjectHandle other = world_.GetOwningActor(child);
                            other != actor) {
                            request(other);
                        }
                    }
                });
            }
        });
    }
}

StringView NetWorldReceiver::TypeNameOf(ObjectHandle object, TypeId& id) const noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), object);
    id = type ? type.Value().Id() : TypeId{};
    return type ? type.Value().Name() : StringView("an unknown type");
}

void NetWorldReceiver::ReportLostTarget(ObjectHandle actor, ObjectHandle parent) noexcept {
    TypeId type;
    TypeId parentType;
    const StringView name = TypeNameOf(actor, type);
    const StringView parentName = TypeNameOf(parent, parentType);
    if (RememberFirst(toldLostTarget_, type)) {
        Log::Error(LogNetGame,
                   "{Type} is attached to a component of {Parent} that does not exist on this "
                   "client, so it follows the root of that actor instead. Do not destroy the "
                   "component here, and check whether it failed to start",
                   name, parentName);
    }
}

void NetWorldReceiver::CheckSocket(ObjectHandle actor, ObjectHandle component,
                                   StringView socket) noexcept {
    if (component.IsNull() || socket.IsEmpty()) {
        return;
    }

    auto known = world_.With<SceneComponent>(
        component, [socket](SceneComponent& scene) noexcept { return scene.HasSocket(socket); });
    if (!known || known.Value()) {
        return;
    }

    TypeId type;
    TypeId componentType;
    const StringView name = TypeNameOf(actor, type);
    const StringView componentName = TypeNameOf(component, componentType);
    if (RememberFirst(toldSocket_, type)) {
        Log::Warning(LogNetGame,
                     "{Type} is attached to socket {Socket}, which {Component} does not have here. "
                     "It stays at the origin of that component until the socket exists",
                     name, socket, componentName);
    }
}

void NetWorldReceiver::ReportUnplaced(ObjectHandle actor, ErrorCode error) noexcept {
    TypeId type;
    const StringView name = TypeNameOf(actor, type);
    if (RememberFirst(toldUnplaced_, type)) {
        Log::Error(LogNetGame,
                   "{Type} cannot be attached where the server attached it: {Error}. It stays at "
                   "that place but does not follow its parent",
                   name, ErrorCodeName(error));
    }
}

} // namespace rocks::net
