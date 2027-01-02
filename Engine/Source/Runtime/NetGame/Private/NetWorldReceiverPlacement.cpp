#include "NetWorldReceiver.h"

#include "NetDeclared.h"
#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"
#include "NetWorldScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetTypeNames.h>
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

bool IsUnder(World& world, ObjectHandle component, ObjectHandle self) noexcept {
    while (!component.IsNull() && component != self) {
        component = ParentOf(world, component);
    }

    return component == self && !self.IsNull();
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

bool IsAmong(Span<const ObjectHandle> objects, ObjectHandle object) noexcept {
    for (const ObjectHandle each : objects) {
        if (each == object) {
            return true;
        }
    }

    return false;
}

double SpeedOf(const Vec3d& velocity) noexcept {
    return velocity.IsFinite() ? velocity.Length() : 0.0;
}

} // namespace

NetWorldReceiver::CompanionPlace
NetWorldReceiver::CompanionPlace::Of(const NetPlacement& placement) noexcept {
    return CompanionPlace{.follows = placement.follows,
                          .mode = placement.mode,
                          .target = placement.target,
                          .declared = placement.declared,
                          .parent = placement.parent.Handle(),
                          .part = placement.part.Handle(),
                          .socket = placement.socket};
}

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
NetWorldReceiver::FindDestination(NetObjectId id, usize part,
                                  const NetPlacement& placement) const noexcept {
    Destination to;
    if (placement.mode != NetPlacementMode::Attached) {
        return to;
    }

    const ObjectHandle parent = placement.parent.Handle();
    auto state = world_.GetActorState(parent);
    const NetObjectId other = Find(parent);
    // component는 자기 Actor의 것에도 붙는다. 그 Actor를 기다리지는 않는다.
    const bool own = part != 0 && other == id;
    const bool starting = state && state.Value() == ActorState::Constructed;
    to.ready = state && (own || !starting) && state.Value() != ActorState::PendingDestroy;
    to.blocker = other;
    if (!state) {
        return to;
    }

    // Root가 아니면 가리킨 component다. 아직 오지 않았으면 여기서 끝난다.
    ObjectHandle named;
    if (placement.target == NetPlacementTarget::Part) {
        named = placement.part.Handle();
        if (named.IsNull() && !replication_->IsPlacementPartLost(
                                  id, part, part != 0 ? partPlacementField_ : Guid{})) {
            to.ready = false;
            to.blockerPart = NetPlacementAnswer::UnknownPart;
            return to;
        }
    } else if (placement.target == NetPlacementTarget::Declared) {
        named = DeclaredAt(world_, parent, placement.declared);
    }

    if (placement.target != NetPlacementTarget::Root) {
        auto component = world_.GetComponentState(named);
        const bool scene =
            component &&
            static_cast<bool>(world_.With<SceneComponent>(named, [](SceneComponent&) noexcept {}));
        // 없어지는 부모의 것은 그대로 가리킨다. 거기에 바르게 붙어 있던 것을 떼지 않는다.
        if (scene && (component.Value() != ComponentState::PendingDestroy || !to.ready)) {
            to.component = named;
            if (component.Value() == ComponentState::Constructed) {
                const uint32 number = PartIndexOf(other, named);
                const Received* entry = received_.Find(parent);
                // 자기 Actor와 함께 시작할 것에는 지금 붙여도 된다. 실행 중에 더한 것은 뒤에
                // 시작한다.
                const bool startsWithActor =
                    starting && (entry == nullptr || number < entry->baseParts);
                to.ready = to.ready && own && startsWithActor;
                to.blockerPart =
                    number != 0 ? number : static_cast<uint32>(FindPlacePart(other, parent, named));
            }

            return to;
        }
    }

    // 이쪽에 없는 component는 기다려도 오지 않는다. 부모의 루트로 대신한다.
    to.component = LastingRootOf(world_, parent);
    if (own && starting && to.component.IsNull()) {
        to.ready = false; // 루트를 시작하며 만드는 Actor다
        return to;
    }

    to.lost = to.ready && (placement.target != NetPlacementTarget::Root || to.component.IsNull());
    return to;
}

bool NetWorldReceiver::FindWantedParent(ObjectHandle component,
                                        ObjectHandle& parent) const noexcept {
    const ObjectHandle actor = world_.GetOwningActor(component);
    const Received* entry = received_.Find(actor);
    if (entry == nullptr || entry->releasing) {
        return false;
    }

    NetPlacement placement;
    usize part = 0;
    if (component == RootOf(world_, actor)) {
        ReceivedState state;
        if (!ReadPlacement(*entry, state)) {
            return false;
        }

        if (IsCompanionSettled(*entry, state.placement)) {
            return false; // 값이 다시 오지 않는다
        }

        placement = state.placement;
    } else {
        ReceivedPart received;
        part = FindPlacePart(entry->id, actor, component);
        if (part == 0 || !ReadPart(entry->id, actor, part, received)) {
            return false;
        }

        placement = received.placement;
    }

    if ((!placement.Follows() && !entry->companion) || placement.mode == NetPlacementMode::None) {
        return false;
    }

    parent = FindDestination(entry->id, part, placement).component;
    return true;
}

NetWorldReceiver::CycleLink NetWorldReceiver::InspectCycle(ObjectHandle component,
                                                           ObjectHandle self) const noexcept {
    CycleLink result;
    bool received = false;
    // 서버가 정하지 않고 자기 Actor 안에서 붙은 것이다. 대개 클래스가 정한 계층이다.
    ObjectHandle inner;
    while (component != self && !component.IsNull()) {
        const ObjectHandle parent = ParentOf(world_, component);
        ObjectHandle wanted;
        if (FindWantedParent(component, wanted)) {
            received = true;
            if (result.misplaced.IsNull() && wanted != parent) {
                result.misplaced = Find(world_.GetOwningActor(component));
            }
        } else if (world_.GetOwningActor(parent) != world_.GetOwningActor(component)) {
            result.loose = result.loose.IsNull() ? component : result.loose;
        } else {
            inner = inner.IsNull() ? component : inner;
        }

        component = parent;
    }

    // 받은 것이 사이에 있으면 그 값이 다시 와서 풀린다. 클래스의 계층을 깨지 않는다.
    if (result.loose.IsNull() && !received) {
        result.loose = inner;
    }

    return result;
}

NetPlacementAnswer NetWorldReceiver::AskAbove(ObjectHandle component, ObjectHandle self,
                                              bool isRoot) const noexcept {
    if (IsUnder(world_, component, self)) {
        const CycleLink link = InspectCycle(component, self);
        // 서버가 정하지 않은 것이 사이에 있으면 옮기며 그것을 뗀다. 값이 다시 오지 않으므로 기다릴
        // 수 없다.
        return link.loose.IsNull() ? NetPlacementAnswer{.state = NetPlacementState::Cycle,
                                                        .blocker = link.misplaced}
                                   : NetPlacementAnswer{};
    }

    NetPlacementAnswer answer;
    ObjectHandle actor;
    NetObjectId object;
    for (; !component.IsNull(); component = ParentOf(world_, component)) {
        const ObjectHandle owner = world_.GetOwningActor(component);
        if (owner != actor) {
            actor = owner;
            object = Find(actor);
            if (!object.IsNull() && answer.placeFirst.IsNull() &&
                replication_->WantsPartPlaces(object)) {
                answer.placeFirst = object;
            }
        }

        if (isRoot && !object.IsNull() && component == RootOf(world_, actor) &&
            replication_->IsPlacePending(object)) {
            return NetPlacementAnswer{.state = NetPlacementState::Behind, .blocker = object};
        }

        // 부분을 찾는 것은 비싸다. 남은 것이 있는 객체에서만 찾는다.
        if (answer.partsAbove.IsNull() && !object.IsNull() &&
            replication_->AwaitsPartPlaces(object)) {
            const usize part = FindPlacePart(object, actor, component);
            const bool pending = part != 0 && replication_->IsPartPlacePending(object, part);
            answer.partsAbove = pending ? object : NetObjectId{};
        }
    }

    return answer;
}

NetPlacementAnswer NetWorldReceiver::PlacementOf(NetObjectId id, ObjectHandle root) const noexcept {
    const Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state) ||
        IsCompanionSettled(*entry, state.placement)) {
        return NetPlacementAnswer{};
    }

    const Destination to = FindDestination(id, 0, state.placement);
    if (!to.ready) {
        return NetPlacementAnswer{.state = NetPlacementState::Missing,
                                  .blocker = to.blocker,
                                  .blockerPart = to.blockerPart};
    }

    // 지금은 줄에 넣기만 한다. 붙는 것은 보는 시각이 닿을 때 다시 묻는다.
    if (OnlyTracks(root, *entry, SampleOf(id, state))) {
        return NetPlacementAnswer{};
    }

    return AskAbove(to.component, RootOf(world_, root), true);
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

    const Destination to = FindDestination(id, 0, placement);
    if (!to.ready || (to.lost && to.component.IsNull())) {
        return; // 아는 자리가 없다. Place가 알린다
    }

    const SocketText socket(world_, to.lost ? Name{} : placement.socket);
    auto place = WorldOf(world_, ToReceived(placement, to.component, socket.View()));
    if (place && world_.SetSpawnTransform(root, place.Value())) {
        entry->follows = placement.follows;
    }
}

bool NetWorldReceiver::IsSelfMoved(ObjectHandle actor) const noexcept {
    return IsAmong(Span<const ObjectHandle>(selfMoved_, selfMovedCount_), actor);
}

void NetWorldReceiver::SetSelfMoved(Span<const ObjectHandle> actors) noexcept {
    ROCKS_ASSERT(actors.Size() <= NetMaxInputMembers);
    ObjectHandle before[NetMaxInputMembers];
    const usize count = selfMovedCount_;
    for (usize at = 0; at < count; ++at) {
        before[at] = selfMoved_[at];
    }

    // 아래에서 게임 코드가 돌 수 있으므로 먼저 바꾼다.
    selfMovedCount_ = actors.Size();
    for (usize at = 0; at < actors.Size(); ++at) {
        selfMoved_[at] = actors[at];
    }

    for (usize at = 0; at < count; ++at) {
        if (!IsSelfMoved(before[at])) {
            FollowSelfMoved(before[at], false);
        }
    }

    const Span<const ObjectHandle> known(before, count);
    for (const ObjectHandle actor : actors) {
        if (!IsAmong(known, actor)) {
            FollowSelfMoved(actor, true);
        }
    }
}

void NetWorldReceiver::FollowSelfMoved(ObjectHandle actor, bool isSelfMoved) noexcept {
    // 남겨 두면 옛 자리가 예측한 것을 덮는다.
    const bool finished = !isSelfMoved || FinishTrack(actor);
    Received* entry = received_.Find(actor);
    if (entry != nullptr && !finished) {
        replication_->RequestPlace(entry->id); // 붙을 곳이 없으면 생길 때 붙는다
    }

    ReceivedState state;
    if (entry == nullptr || !entry->placed || !ReadPlacement(*entry, state) ||
        !state.placement.Follows() || state.placement.mode != NetPlacementMode::World) {
        return;
    }

    const NetObjectId id = entry->id;
    const bool isStale = entry->follows != state.placement.follows;
    entry->resumes = !isSelfMoved && view_.IsValid();
    entry->exact = entry->exact && !isSelfMoved;
    (void)world_.SetActorMovedByServer(actor, !isSelfMoved);
    // 조종이 끝났다는 것보다 서버의 자리가 먼저 왔으면 그때 놓지 않았다.
    if (!isSelfMoved && (isStale || view_.IsValid())) {
        replication_->RequestPlace(id);
    }
}

bool NetWorldReceiver::Place(NetObjectId id, ObjectHandle root) noexcept {
    SettleSavedParts(id, root); // 통지를 받은 코드가 바꿀 수 있으므로 그 뒤에 찾는다
    Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state)) {
        return true;
    }

    const NetPlacement& placement = state.placement;
    if (IsCompanionSettled(*entry, placement)) {
        return true;
    }

    const bool follows = placement.Follows();
    // 자리가 없으면 속도도 없다. 위치를 복제하지 않는, 레벨에 놓인 물체를 멈추지 않는다.
    const bool hasPlace = placement.mode != NetPlacementMode::None;
    // 레벨에 놓인 것은 처음 자리를 정한 적이 없고, 저장된 대로 서버가 옮기는 것일 수 있다. 딸린
    // 것은 붙이는 일이 남아 있다.
    const bool settled = !entry->companion && (entry->placed || !entry->bound);
    if (!follows && settled && entry->follows == placement.follows) {
        // 이쪽이 옮기는 객체다. 처음 자리는 끝내기 전에 정했고 처음 속도만 준다.
        if (!entry->placed) {
            entry->placed = true;
            if (hasPlace) {
                world_.SetReceivedVelocity(root, state.velocity);
            }
        }

        return true;
    }

    // 이쪽이 예측하며 옮긴다. 떼는 것만 서버를 따른다.
    const bool isSelfMoved =
        follows && placement.mode == NetPlacementMode::World && IsSelfMoved(root);
    if (isSelfMoved && entry->placed && ParentOf(world_, RootOf(world_, root)).IsNull()) {
        entry->exact = false; // 이제 entry->sample에 있지 않다
        (void)world_.SetActorMovedByServer(root, false);
        return true;
    }

    const NetPlaceSample sample = SampleOf(id, state);
    const bool canTrack = CanTrack(root, *entry, placement);
    if (canTrack && Track(root, *entry, sample)) {
        return true;
    }

    const bool resumes = entry->resumes && !isSelfMoved && follows;
    const auto here =
        world_.With<SceneComponent>(RootOf(world_, root), [](SceneComponent& scene) noexcept {
            return scene.TryWorldTransform();
        });
    // 서버가 옮기는 것으로 바꾸면 body의 속도가 없어지므로 먼저 읽는다.
    auto moving = world_.With<Actor>(root, [](Actor& value) noexcept { return value.Velocity(); });
    const double speed = math::Max(moving ? SpeedOf(moving.Value()) : 0.0, SpeedOf(state.velocity));
    if (follows) {
        (void)world_.SetActorMovedByServer(root, true);
    }

    bool moved = !hasPlace;
    if (hasPlace && !MoveRoot(id, root, *entry, placement, speed, moved)) {
        return false;
    }

    if (entry->companion && !moved) {
        return true; // 놓았다고 적으면 루트가 생겨도 놓지 않는다
    }

    entry->placed = true;
    entry->companionPlace = CompanionPlace::Of(placement);
    entry->follows = placement.follows;
    entry->teleports = placement.teleports;
    entry->resumes = false;
    entry->sample = sample;
    entry->sample.speed = entry->speed;
    KeepTrack(root, *entry, canTrack);
    if (resumes && here) {
        ResumeTrack(root, *entry, here.Value());
    }

    if (!follows || isSelfMoved) {
        (void)world_.SetActorMovedByServer(root, false);
    }

    if (hasPlace) {
        world_.SetReceivedVelocity(root, state.velocity);
    }

    return true;
}

bool NetWorldReceiver::MoveRoot(NetObjectId id, ObjectHandle actor, Received& entry,
                                const NetPlacement& placement, double speed, bool& moved) noexcept {
    const ObjectHandle root = LastingRootOf(world_, actor);
    if (root.IsNull()) {
        // 루트가 생기면 다시 온다. 받은 것은 World::TakeRerootedActors가 알린다.
        if (entry.companion && !NoteRootless(actor, actor)) {
            return false;
        }

        return FindDestination(id, 0, placement).ready;
    }

    const bool sameRoot = entry.placed && entry.root == root;
    MoveRequest request;
    request.named = actor;
    request.component = root;
    // 딸린 것은 그사이 이쪽이 움직였다.
    request.restarts = !sameRoot || entry.companion || entry.teleports != placement.teleports;
    request.reach = JumpDistance + JumpSeconds * math::Max(speed, entry.speed);
    if (!MoveTo(id, placement, request)) {
        return false;
    }

    moved = request.moved;
    entry.exact = request.moved && request.exact;
    if (auto after = LocationOf(root); after && moved) {
        NoteSample(entry, root, request.parent, after.Value(), request.restarts);
    }

    return true;
}

bool NetWorldReceiver::MoveTo(NetObjectId id, const NetPlacement& placement,
                              MoveRequest& request) noexcept {
    const ObjectHandle component = request.component;
    Destination to = FindDestination(id, request.part, placement);
    if (to.ready && IsUnder(world_, to.component, component)) {
        const ObjectHandle loose = InspectCycle(to.component, component).loose;
        if (loose.IsNull()) {
            return false;
        }

        // 떼는 통지를 받은 코드가 붙을 곳을 바꿨을 수 있다.
        ReportLoosened(loose, component);
        if (!NoteLoosenedCompanion(loose)) {
            return false;
        }

        DetachInPlace(world_, loose);
        to = FindDestination(id, request.part, placement);
        if (IsUnder(world_, to.component, component)) {
            return false;
        }
    }

    if (!to.ready) {
        return false;
    }

    if (to.lost) {
        ReportLostTarget(request.named, placement.parent.Handle());
        if (to.component.IsNull()) {
            if (!NoteRootless(world_.GetOwningActor(component), placement.parent.Handle())) {
                return false;
            }

            DetachInPlace(world_, component);
            return true;
        }
    }

    const SocketText socket(world_, to.lost ? Name{} : placement.socket);
    CheckSocket(request.named, to.component, socket.View());
    ReceivedPlacement next = ToReceived(placement, to.component, socket.View());
    auto target = WorldOf(world_, next);
    auto before = LocationOf(component);
    if (!target || !before) {
        return false;
    }

    request.exact = !to.lost;
    next.teleport =
        request.restarts || (target.Value().translation - before.Value()).Length() > request.reach;
    const auto apply = [&next](SceneComponent& scene) noexcept {
        return scene.ApplyReceivedPlacement(next);
    };
    if (auto applied = world_.With<SceneComponent>(component, apply); !applied) {
        // 통지를 받은 코드가 붙을 곳을 이것 아래에 두었거나 없앴으면 다시 정한다.
        if (IsTransientError(applied.Error()) || IsGoneError(applied.Error()) ||
            IsUnder(world_, to.component, component)) {
            return false;
        }

        ReportUnplaced(request.named, applied.Error());
        request.exact = false;
        next = ReceivedPlacement{.transform = target.Value(), .teleport = next.teleport};
        if (auto freed = world_.With<SceneComponent>(component, apply);
            !freed && IsTransientError(freed.Error())) {
            return false;
        }
    }

    request.parent = next.parent;
    request.moved = true;
    return true;
}

Result<void> NetWorldReceiver::MoveShown(ObjectHandle root, const Received& entry,
                                         const NetShownPlace& shown) noexcept {
    const NetPlaceLink& link = entry.sample.link;
    const SocketText socket(world_, link.socket);
    const ReceivedPlacement next{
        .parent = entry.parent,
        .socket = socket.View(),
        .transform = shown.transform,
        .absoluteLocation = (link.absolute & NetPlacement::AbsoluteLocation) != 0,
        .absoluteRotation = (link.absolute & NetPlacement::AbsoluteRotation) != 0,
        .absoluteScale = (link.absolute & NetPlacement::AbsoluteScale) != 0,
        .welded = link.welded,
        .teleport = shown.jumps};
    return world_.With<SceneComponent>(root, [&next](SceneComponent& scene) noexcept {
        return scene.ApplyReceivedPlacement(next);
    });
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
    SettleSavedParts(id, root);
    const Received* entry = received_.Find(root);
    ReceivedState state;
    if (entry == nullptr || !ReadPlacement(*entry, state) ||
        IsCompanionSettled(*entry, state.placement)) {
        return false;
    }

    // 바꾸지 않으면 이쪽이 옮기던 것이 기다리는 동안 계속 떨어진다.
    if (state.placement.Follows()) {
        (void)world_.SetActorMovedByServer(root, true);
    }

    return DetachMisplaced(id, 0, RootOf(world_, root), state.placement);
}

bool NetWorldReceiver::DetachMisplaced(NetObjectId id, usize part, ObjectHandle component,
                                       const NetPlacement& placement) noexcept {
    const ObjectHandle parent = ParentOf(world_, component);
    if (placement.mode != NetPlacementMode::Attached || parent.IsNull()) {
        return false;
    }

    const Destination to = FindDestination(id, part, placement);
    const SocketText socket(world_, to.lost ? Name{} : placement.socket);
    auto same = world_.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return to.component == parent && scene.AttachSocketName() == socket.View();
    });
    if (!same || same.Value()) {
        return false;
    }

    DetachInPlace(world_, component);
    if (part == 0) {
        (void)tracks_.Erase(world_.GetOwningActor(component));
    }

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

bool NetWorldReceiver::NoteRootless(ObjectHandle actor, ObjectHandle rootless) noexcept {
    for (const RootlessPlace& entry : rootless_) {
        if (entry.actor == actor && entry.rootless == rootless) {
            return true;
        }
    }

    return static_cast<bool>(rootless_.TryPushBack({.actor = actor, .rootless = rootless}));
}

bool NetWorldReceiver::NoteLoosenedCompanion(ObjectHandle loose) noexcept {
    const ObjectHandle actor = world_.GetOwningActor(loose);
    const Received* entry = received_.Find(actor);
    ReceivedState state;
    if (entry == nullptr || entry->releasing || loose != RootOf(world_, actor) ||
        !ReadPlacement(*entry, state) || !IsCompanionSettled(*entry, state.placement) ||
        FindDestination(entry->id, 0, state.placement).component != ParentOf(world_, loose)) {
        return true; // 서버가 놓은 자리가 아니거나 값이 다시 온다
    }

    for (const ObjectHandle known : loosened_) {
        if (known == actor) {
            return true;
        }
    }

    return static_cast<bool>(loosened_.TryPushBack(actor));
}

void NetWorldReceiver::ReturnLoosened() noexcept {
    for (usize index = loosened_.Size(); index-- > 0;) {
        const ObjectHandle actor = loosened_[index];
        Received* entry = received_.Find(actor);
        const ObjectHandle root = RootOf(world_, actor);
        ReceivedState state;
        // 새 값이 왔거나 이쪽 게임이 다른 곳에 붙였으면 할 일이 없다.
        if (entry != nullptr && !entry->releasing && !root.IsNull() &&
            ParentOf(world_, root).IsNull() && ReadPlacement(*entry, state) &&
            IsCompanionSettled(*entry, state.placement)) {
            const Destination to = FindDestination(entry->id, 0, state.placement);
            if (IsUnder(world_, to.component, root)) {
                continue; // 지금 붙이면 고리를 이루는 다른 것을 떼게 된다
            }

            entry->companionPlace = CompanionPlace{};
            replication_->RequestPlace(entry->id);
        }

        (void)loosened_.TryRemoveAtSwap(index);
    }
}

void NetWorldReceiver::RequestRerooted() noexcept {
    for (usize index = rootless_.Size(); index-- > 0;) {
        const RootlessPlace entry = rootless_[index];
        const NetObjectId id = Find(entry.actor);
        const bool rooted = !LastingRootOf(world_, entry.rootless).IsNull();
        if (rooted && !id.IsNull()) {
            replication_->RequestPlace(id);
            replication_->RequestPlaceParts(id);
        }

        if (rooted || id.IsNull() || !world_.HasActor(entry.rootless)) {
            (void)rootless_.TryRemoveAtSwap(index);
        }
    }

    if (!world_.TakeRerootedActors(rerooted_)) {
        return; // 적힌 것은 World에 남아 있다
    }

    const auto request = [this](ObjectHandle actor) noexcept {
        if (const NetObjectId id = Find(actor); !id.IsNull()) {
            replication_->RequestPlace(id);
            replication_->RequestPlaceParts(id);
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
    return type ? NetTypeName(type.Value()) : StringView("an unknown type");
}

void NetWorldReceiver::ReportLostTarget(ObjectHandle object, ObjectHandle parent) noexcept {
    TypeId type;
    TypeId parentType;
    const StringView name = TypeNameOf(object, type);
    const StringView parentName = TypeNameOf(parent, parentType);
    if (RememberFirst(toldLostTarget_, type)) {
        Log::Error(LogNetGame,
                   "{Type} is attached to a component of {Parent} that does not exist on this "
                   "client, so it follows the root of that actor instead. Do not destroy the "
                   "component here, and check whether it failed to start",
                   name, parentName);
    }
}

void NetWorldReceiver::ReportLoosened(ObjectHandle loose, ObjectHandle moved) noexcept {
    const ObjectHandle actor = world_.GetOwningActor(loose);
    if (Find(actor).IsNull() || IsCompanion(actor)) {
        return; // 이쪽의 것이다. 서버가 옮기면 따라간다
    }

    TypeId type;
    TypeId movedType;
    const StringView name = TypeNameOf(actor, type);
    const StringView movedName = TypeNameOf(moved, movedType);
    if (RememberFirst(toldLoosened_, type)) {
        Log::Warning(LogNetGame,
                     "This client attached a {Type}, which the server replicates, below a {Moved} "
                     "that the server now attaches to it. It was detached where it is. "
                     "Attach replicated actors on the server only",
                     name, movedName);
    }
}

void NetWorldReceiver::CheckSocket(ObjectHandle object, ObjectHandle component,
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
    const StringView name = TypeNameOf(object, type);
    const StringView componentName = TypeNameOf(component, componentType);
    if (RememberFirst(toldSocket_, type)) {
        Log::Warning(LogNetGame,
                     "{Type} is attached to socket {Socket}, which {Component} does not have here. "
                     "It stays at the origin of that component until the socket exists",
                     name, socket, componentName);
    }
}

void NetWorldReceiver::ReportUnplaced(ObjectHandle object, ErrorCode error) noexcept {
    TypeId type;
    const StringView name = TypeNameOf(object, type);
    if (RememberFirst(toldUnplaced_, type)) {
        Log::Error(LogNetGame,
                   "{Type} cannot be attached where the server attached it: {Error}. It stays at "
                   "that place but does not follow its parent",
                   name, ErrorCodeName(error));
    }
}

} // namespace rocks::net
