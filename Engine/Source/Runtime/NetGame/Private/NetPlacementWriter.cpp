#include "NetPlacementWriter.h"

#include "NetGameLog.h"
#include "NetInterestSource.h"
#include "NetPlaceSearch.h"
#include "NetTold.h"
#include "NetWorldErrors.h"
#include "NetWorldScene.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {

NetPlacementWriter::NetPlacementWriter(World& world, NetServerReplication& replication,
                                       const NetPlacementSource& source,
                                       NetInterestSource& interest) noexcept
    : world_(world), replication_(replication), source_(source), interest_(interest),
      moved_(NetAllocator()), taken_(NetAllocator()), fields_(NetAllocator()),
      links_(NetAllocator()), recheck_(NetAllocator()), toldUnreachable_(NetAllocator()),
      toldInvalid_(NetAllocator()), toldSocket_(NetAllocator()), toldLoose_(NetAllocator()) {
}

Result<ObjectHandle> NetPlacementWriter::TryCreate(ObjectHandle actor, bool companion) noexcept {
    using Created = Result<ObjectHandle>;
    auto transform = world_.NewNetObject(actor, ObjectTypeIdOf<NetTransform>());
    if (!transform) {
        return transform;
    }

    if (firstFields_[0] == Guid{}) {
        FindFields(transform.Value());
    }

    // 다음 Update가 실패해도 원점이 나가지 않게 지금 자리를 넣어 둔다.
    const WriteRequest request{
        .actor = actor, .transform = transform.Value(), .companion = companion};
    if (auto written = Write(request); !written) {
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
    if (replication_.IsCompanion(replication_.Find(actor))) {
        auto written = world_.With<NetTransform>(
            transform, [](NetTransform& value) noexcept { return value.Placement(); });
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        if (auto kept = links_.InsertOrAssign(actor, LinkOf(written.Value(), {})); !kept) {
            return Result<void>::Failure(kept.Error());
        }

        for (const ObjectHandle object : {actor, transform}) {
            if (auto limited = SendAllOnlyFirst(object); !limited) {
                return limited;
            }
        }

        MarkChanged(actor);
        return Result<void>::Success();
    }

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

Result<void> NetPlacementWriter::SendAllOnlyFirst(ObjectHandle object) noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    fields_.Clear();
    const TypeLease& lease = type.Value();
    for (uint32 number = 0; number < lease.NetFieldCount(); ++number) {
        if (auto added = fields_.TryPushBack(lease.Schema().fields[lease.NetFieldAt(number)].id);
            !added) {
            return added;
        }
    }

    return replication_.SetInitialOnlyFields(object, fields_.View());
}

void NetPlacementWriter::Drop(ObjectHandle actor, ObjectHandle transform) noexcept {
    (void)links_.Erase(actor);
    (void)world_.TrackActorTransform(actor, ActorTransformTracking::None);
    (void)world_.DropNetObject(actor, transform);
    MarkAttachedTo(actor);
}

void NetPlacementWriter::MarkChanged(ObjectHandle actor) noexcept {
    world_.MarkActorMoved(actor, false);
    MarkAttachedTo(actor);
}

void NetPlacementWriter::MarkAttachedTo(ObjectHandle actor) noexcept {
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

Result<Span<const MovedActor>> NetPlacementWriter::Take() noexcept {
    using Taken = Result<Span<const MovedActor>>;
    for (const ObjectHandle actor : recheck_) {
        world_.MarkActorMoved(actor, false);
    }

    recheck_.Clear();
    if (auto taken = world_.TakeMovedActors(taken_); !taken) {
        return Taken::Failure(taken.Error()); // 적힌 것은 World에 남아 있다
    }

    // 거의 모든 것이 패스의 첫 Take에서 나온다. 옮겨 적으면 큰 목록이 둘 필요하다.
    if (moved_.IsEmpty()) {
        Array<MovedActor> spare = Move(moved_);
        moved_ = Move(taken_);
        taken_ = Move(spare);
        return Taken::Success(moved_.View());
    }

    if (auto kept = moved_.TryAppend(taken_.View()); !kept) {
        // 그대로 되돌린다. 그사이 붙은 것은 이미 isLoose를 거짓으로 적었고, 하나라도 거짓이면
        // 거짓이다.
        for (const MovedActor& moved : taken_) {
            world_.MarkActorMoved(moved);
        }

        return Taken::Failure(kept.Error());
    }

    return Taken::Success(taken_.View());
}

void NetPlacementWriter::Update() noexcept {
    constexpr usize BatchSize = BorrowBatch<Actor>::MaxCount;
    for (usize from = 0; from < moved_.Size(); from += BatchSize) {
        UpdateBatch(moved_.View().Mid(from, BatchSize));
    }

    const usize used = moved_.Size();
    moved_.Clear();
    taken_.Clear();
    movedTrim_.EndPass(used, moved_, taken_);
}

void NetPlacementWriter::UpdateBatch(Span<const MovedActor> moved) noexcept {
    constexpr uint32 BatchSize = BorrowBatch<Actor>::MaxCount;
    const auto count = static_cast<uint32>(moved.Size());
    ObjectHandle handles[BatchSize];
    ObjectHandle roots[BatchSize];
    ObjectHandle transforms[BatchSize];
    BorrowBatch<Actor> actors;
    BorrowBatch<SceneComponent> scenes;
    BorrowBatch<NetTransform> written;
    const ObjectAccessContext access = world_.Access();
    // 빌린 주소는 이 문맥에서만 쓴다.
    const ObjectAccessScope scope(access);
    bool isBorrowed = readsAtOnce_;
    if (isBorrowed) {
        for (uint32 index = 0; index < count; ++index) {
            const NetObjectId object = replication_.Find(moved[index].actor);
            handles[index] = object.IsNull() ? ObjectHandle{} : moved[index].actor;
            transforms[index] = object.IsNull() ? ObjectHandle{} : TransformOf(object);
        }

        ObjectRegistry& objects = world_.Objects();
        isBorrowed =
            objects.ResolveMany(access, Span<const ObjectHandle>(handles, count), actors).IsOk() &&
            objects.ResolveMany(access, Span<const ObjectHandle>(transforms, count), written)
                .IsOk();
        for (uint32 index = 0; isBorrowed && index < count; ++index) {
            const Actor* const actor = actors.At(index);
            roots[index] = actor != nullptr ? actor->RootComponent() : ObjectHandle{};
        }

        isBorrowed =
            isBorrowed &&
            objects.ResolveMany(access, Span<const ObjectHandle>(roots, count), scenes).IsOk();
    }

    for (uint32 index = 0; index < count; ++index) {
        const MovedActor& entry = moved[index];
        const NetObjectId object = replication_.Find(entry.actor);
        if (object.IsNull()) {
            continue;
        }

        const WriteRequest request{.actor = entry.actor,
                                   .object = object,
                                   .transform = TransformOf(object),
                                   .companion = replication_.IsCompanion(object),
                                   .teleported = entry.teleported,
                                   .ownMoved = entry.ownMoved,
                                   .ownTeleported = entry.ownTeleported};
        Vec3d location;
        // 한 묶음이라도 빌리지 못했으면 하나씩 읽어 하나씩 실패한다.
        const bool atOnce = isBorrowed && WriteAtOnce(request,
                                                      Located{.actor = actors.At(index),
                                                              .rootHandle = roots[index],
                                                              .root = scenes.At(index),
                                                              .transformHandle = transforms[index],
                                                              .transform = written.At(index)},
                                                      location);
        if (!atOnce && !Write(request)) {
            world_.MarkActorMoved(entry);
        }

        writtenAtOnce_ += atOnce ? 1 : 0;
        interest_.NoteMoved(entry, object, atOnce ? &location : nullptr);
    }
}

void NetPlacementWriter::WriteLast(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (object.IsNull()) {
        return;
    }

    MovedActor last = world_.TakeActorTeleport(actor);
    // 꺼냈지만 아직 쓰지 않은 순간이동이 있을 수 있다.
    for (const MovedActor& moved : moved_) {
        if (moved.actor == actor) {
            last.teleported = last.teleported || moved.teleported;
            last.ownTeleported = last.ownTeleported || moved.ownTeleported;
        }
    }

    (void)Write({.actor = actor,
                 .object = object,
                 .transform = TransformOf(object),
                 .companion = replication_.IsCompanion(object),
                 .teleported = last.teleported,
                 .ownTeleported = last.ownTeleported,
                 .last = true});
}

ObjectHandle NetPlacementWriter::TransformOf(NetObjectId object) const noexcept {
    // 언제나 있는 첫 기본 부분이다(NetReplicatedTypes::ReadBaseParts).
    const Span<const NetObjectPart> parts = replication_.Parts(object);
    return parts.Size() > 1 ? parts[1].object : ObjectHandle{};
}

Result<void> NetPlacementWriter::Track(ObjectHandle actor, NetObjectId object,
                                       bool followsParent) noexcept {
    const bool wide = followsParent || interest_.NeedsParentMoves(actor, object);
    return world_.TrackActorTransform(actor, wide ? ActorTransformTracking::WithParent
                                                  : ActorTransformTracking::Own);
}

Result<NetPlacementWriter::ActorState>
NetPlacementWriter::ReadActor(ObjectHandle actor) const noexcept {
    return world_.With<Actor>(actor, [](Actor& value) noexcept {
        return ActorState{.root = value.RootComponent(),
                          .follows = value.Replication().replicateTransform,
                          .velocity = value.Velocity()};
    });
}

bool NetPlacementWriter::WriteAtOnce(const WriteRequest& request, const Located& at,
                                     Vec3d& location) noexcept {
    // 딸린 것은 붙은 곳을 기억해야 하고, 순간이동은 횟수를 올려야 한다.
    if (request.companion || request.teleported || request.ownTeleported) {
        return false;
    }

    if (at.actor == nullptr || at.root == nullptr || at.transform == nullptr ||
        at.transformHandle != request.transform) {
        return false;
    }

    // 게임이 재정의할 수 있다. 그 안에서 루트를 바꿀 수도 있으므로 먼저 부른다.
    const Vec3d velocity = at.actor->Velocity();
    if (!velocity.IsFinite() || at.actor->RootComponent() != at.rootHandle) {
        return false;
    }

    // 부모가 없으면 적을 이동은 자기 것뿐이다. 이미 그렇게 적고 있어야 Track이 할 일이 없다.
    SceneComponent& root = *at.root;
    if (!root.Parent().IsNull() || root.PlacementTracking() != ActorTransformTracking::Own) {
        return false;
    }

    const NetPlacement current = at.transform->Placement();
    if (current.mode != NetPlacementMode::World ||
        current.Follows() != at.actor->Replication().replicateTransform) {
        return false;
    }

    NetPlacement next = current;
    NetPlacementSource::Clear(next);
    next.mode = NetPlacementMode::World;
    next.absolute = NetPlacementSource::AbsoluteFlags(root);
    NetPlacementSource::SetTransform(next, root.WorldTransformOrComponents());
    if (NetPlacementSource::Repair(next, current)) {
        return false; // 오류를 알리는 것은 Write다
    }

    location = root.WorldLocation();
    at.transform->SetPlacement(next);
    at.transform->SetVelocity(velocity);
    // Write의 끝과 같다. 멈춘 뒤의 0이 한 번 더 나가야 한다. 루트에 부모가 없는 것을 방금 보았다.
    if (velocity != Vec3d()) {
        world_.MarkActorMoved(
            MovedActor{.actor = request.actor, .ownMoved = true, .isLoose = true});
    }

    return true;
}

Result<void> NetPlacementWriter::Write(const WriteRequest& request) noexcept {
    const ObjectHandle actor = request.actor;
    const NetObjectId object = request.object;
    const ObjectHandle transform = request.transform;
    const bool last = request.last;
    const auto state = ReadActor(actor);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    auto known = world_.With<NetTransform>(
        transform, [](NetTransform& value) noexcept { return value.Placement(); });
    if (!known) {
        return Result<void>::Failure(known.Error());
    }

    const NetPlacement& current = known.Value();
    if (!request.ownMoved && !last && !request.companion &&
        current.mode == NetPlacementMode::Attached) {
        return Track(actor, object, false); // 상대 값은 그대로다
    }

    NetPlacement next = current;
    // 딸린 것은 받는 쪽이 옮기지만 붙은 채로 보낸다. 등록하기 앞에는 월드 자리다.
    const bool follows = state.Value().follows && !request.companion;
    const bool toggled = current.Follows() != follows;
    next.follows = toggled ? NetPlacement::NextCount(current.follows) : current.follows;
    Transform world;
    bool hasWorld = false;
    if (current.mode == NetPlacementMode::None && !follows && IsKeptInPlace(actor)) {
        // 받는 쪽에도 저장된 자리에 있다.
        next.teleports =
            request.ownTeleported ? NetPlacement::NextCount(current.teleports) : current.teleports;
        auto written = world_.With<NetTransform>(
            transform, [&](NetTransform& value) noexcept { value.SetPlacement(next); });
        if (!written) {
            return written;
        }

        return Track(actor, object, false);
    }

    auto read =
        request.companion && !object.IsNull()
            ? ReadCompanion(actor, object, state.Value().root, last, next, world, hasWorld)
            : ReadRoot(actor, object, state.Value().root, follows, last, next, world, hasWorld);
    if (!read) {
        return read;
    }

    // 월드 값으로 보내는 것만 부모와 함께 순간이동한다. 붙은 것의 상대 값은 이어진다.
    const bool teleported =
        next.mode == NetPlacementMode::World ? request.teleported : request.ownTeleported;
    next.teleports = teleported ? NetPlacement::NextCount(current.teleports) : current.teleports;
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

    Link* const link = links_.Find(actor);
    const Link now = link != nullptr ? LinkOf(next, ParentOf(world_, state.Value().root)) : Link{};
    if (link != nullptr) {
        if (auto linked = Relink(transform, *link, now, next); !linked && !last) {
            return linked;
        }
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

    if (link != nullptr) {
        *link = now;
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
        return Track(actor, object, false);
    }

    auto read = NetPlacementSource::ReadValues(world_, root);
    if (!read) {
        // 없어지는 루트다. 바뀌면 World가 다시 적는다.
        return IsGoneError(read.Error()) ? Track(actor, object, false)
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

    Name socket;
    if (attachment.found) {
        auto named = FindSocket(actor, root, socket);
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        attachment.found = named.Value();
    }

    // 붙은 채 월드 값으로 보내는 것만 부모의 이동도 본다. 정한 뒤에 월드 자리를 읽어야 다음 이동을
    // 적는다.
    const bool followsParent = !parent.IsNull() && !attachment.found;
    if (auto tracked = Track(actor, object, followsParent); !tracked) {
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
        NetPlacementSource::Attach(next, attachment, parent, socket);
        next.welded = read.Value().welded;
    }

    return Result<void>::Success();
}

Result<bool> NetPlacementWriter::FindSocket(ObjectHandle actor, ObjectHandle link,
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
        if (auto added = recheck_.TryPushBack(actor); !added) {
            return Found::Failure(added.Error());
        }
    }

    if (RememberFirst(toldSocket_, source_.TypeOf(actor))) {
        Log::Error(LogNetGame,
                   "The name of the socket actor #{Slot} is attached to cannot be sent: "
                   "{Error}. Clients see where the actor is, but not attached",
                   actor.slot, ErrorCodeName(error));
    }

    return Found::Success(false);
}

NetPlacementWriter::Link NetPlacementWriter::LinkOf(const NetPlacement& placement,
                                                    ObjectHandle parent) const noexcept {
    Link link{.mode = placement.mode, .absolute = placement.absolute};
    if (placement.mode == NetPlacementMode::Attached) {
        link.target = placement.target;
        link.parent = replication_.FindReference(placement.target == NetPlacementTarget::Part
                                                     ? placement.part.Handle()
                                                     : placement.parent.Handle());
        link.declared = placement.declared;
        link.socket = placement.socket;
        link.welded = placement.welded;
    } else {
        link.hidden = parent;
    }

    return link;
}

Result<void> NetPlacementWriter::Relink(ObjectHandle transform, const Link& known, const Link& link,
                                        NetPlacement& next) noexcept {
    if (link == known) {
        return Result<void>::Success();
    }

    auto resent = replication_.ResendInitialFields(transform);
    if (resent) {
        // 짝수인 채 숫자만 바뀐다. 받는 쪽은 숫자가 다르면 한 번 놓는다.
        next.follows = NetPlacement::NextCount(NetPlacement::NextCount(next.follows));
    }

    return resent;
}

// 딸린 Actor가 붙을 곳이다.
class NetPlacementWriter::CompanionRules final : public NetPlaceRules {
public:
    CompanionRules(NetPlacementWriter& writer, ObjectHandle actor, NetObjectId object) noexcept
        : writer_(writer), actor_(actor), object_(object) {
    }

    NetAttachment NameOf(ObjectHandle at, ObjectHandle) noexcept override {
        const NetServerReplication& replication = writer_.replication_;
        const ObjectHandle owner = writer_.world_.GetOwningActor(at);
        if (owner == actor_) {
            return NetAttachment{.parent = owner}; // 받는 쪽은 자기를 기다릴 수 없다
        }

        NetAttachment result = writer_.source_.Find(object_, at);
        const NetObjectId parent = replication.Find(owner);
        isInCell_ = isInCell_ || (!result.found && replication.IsInStreamedLevel(parent));

        if (result.found && writer_.WaitsFor(owner, actor_)) {
            result.found = false;
            if (!writer_.recheck_.TryPushBack(actor_)) {
                lost_ = true;
            }
        }

        return result;
    }

    Result<bool> FindSocket(ObjectHandle link, Name& socket) noexcept override {
        return writer_.FindSocket(actor_, link, socket);
    }

    // 다른 레벨의 셀에 놓여 가리킬 수 없는 조상이 있는지다. 받는 연결이 다른 것은 묻지 않는다.
    // 딸린 것이 곧 맞춰 따라간다.
    bool IsInCell() const noexcept {
        return isInCell_;
    }

    // 다시 정할 것을 적을 메모리가 없었다.
    bool HasLost() const noexcept {
        return lost_;
    }

private:
    NetPlacementWriter& writer_;
    ObjectHandle actor_;
    NetObjectId object_;
    bool isInCell_ = false;
    bool lost_ = false;
};

Result<void> NetPlacementWriter::ReadCompanion(ObjectHandle actor, NetObjectId object,
                                               ObjectHandle root, bool last, NetPlacement& next,
                                               Transform& world, bool& hasWorld) noexcept {
    NetPlacementSource::Clear(next);
    if (root.IsNull()) {
        return Track(actor, object, false);
    }

    auto read = NetPlacementSource::ReadValues(world_, root);
    if (!read) {
        return IsGoneError(read.Error()) ? Track(actor, object, false)
                                         : Result<void>::Failure(read.Error());
    }

    const NetComponentValues& own = read.Value();
    CompanionRules rules(*this, actor, object);
    auto found = FindNetPlace(world_, root, own, rules);
    if (!found || rules.HasLost()) {
        return Result<void>::Failure(found ? ErrorCode::OutOfMemory : found.Error());
    }

    const NetFoundPlace& place = found.Value();
    const bool attached = place.attachment.found;
    const bool followsParent = !own.parent.IsNull() && (!attached || place.link != root);
    if (auto tracked = Track(actor, object, followsParent); !tracked) {
        return tracked;
    }

    // 정한 뒤에 월드 자리를 읽어야 부모의 다음 이동을 적는다.
    auto here = world_.With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.WorldTransformOrComponents(); });
    if (!here) {
        return Result<void>::Failure(here.Error());
    }

    world = here.Value();
    hasWorld = last && attached && world.IsValid();
    NetPlacementSource::SetTransform(next, attached ? place.place : world);
    next.absolute = own.absolute;
    if (attached) {
        NetPlacementSource::Attach(next, place.attachment, place.at, place.socket);
        next.welded = own.welded;
        return Result<void>::Success();
    }

    next.mode = NetPlacementMode::World;
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    if (rules.IsInCell() && origin != nullptr && !last &&
        RememberFirst(toldLoose_, origin->instance->prefab.value)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Warning(LogNetGame,
                     "{Type} of prefab {Prefab} does not replicate and is attached to an actor "
                     "placed in a streaming level, which some clients may not have loaded. Clients "
                     "create it where it is now, and it does not follow that actor there. Turn on "
                     "its replication",
                     type ? NetTypeName(type.Value()) : StringView("An actor"),
                     origin->instance->prefab.value);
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
