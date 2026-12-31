#include "NetInterestSource.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldScene.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/ActorReplication.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace net_interest_source_detail {

// component의 자리가 무엇을 따르는지다.
struct Anchor {
    ObjectHandle parent{};
    bool isAbsolute = false;
};

Anchor AnchorOf(World& world, ObjectHandle component) noexcept {
    auto anchor = world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return Anchor{.parent = scene.Parent(), .isAbsolute = scene.IsAbsoluteLocation()};
    });
    return anchor ? anchor.Value() : Anchor{};
}

Result<Vec3d> PlaceOf(World& world, ObjectHandle actor) noexcept {
    return world.With<SceneComponent>(
        RootOf(world, actor), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
}

Vec3d ScaleOf(World& world, ObjectHandle actor) noexcept {
    auto scale = world.With<SceneComponent>(
        RootOf(world, actor), [](SceneComponent& scene) noexcept { return scene.WorldScale3D(); });
    return scale ? scale.Value() : Vec3d(1.0, 1.0, 1.0);
}

} // namespace net_interest_source_detail

NetInterestSource::NetInterestSource(World& world, NetServerReplication& replication) noexcept
    : world_(world), replication_(replication), cellLevels_(NetAllocator()), cells_(NetAllocator()),
      toldRange_(NetAllocator()), toldPriority_(NetAllocator()), toldLost_(NetAllocator()),
      toldEverywhere_(NetAllocator()) {
}

bool NetInterestSource::IsSpatial(NetObjectId object) const noexcept {
    return replication_.FilterOf(object) == NetObjectFilter::Spatial;
}

ObjectHandle NetInterestSource::ActorAt(uint32 index) const noexcept {
    const Span<const NetObjectPart> parts = replication_.Parts(replication_.IdAt(index));
    return parts.IsEmpty() ? ObjectHandle{} : parts[0].object;
}

bool NetInterestSource::IsFirst(Array<TypeId>& told, ObjectHandle actor) const noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), actor);
    return RememberFirst(told, type ? type.Value().Id() : TypeId{});
}

bool NetInterestSource::CheckSetting(ObjectHandle actor, float value, StringView what,
                                     Array<TypeId>& told) const noexcept {
    const bool isUsable = math::IsFinite(value) && value > 0.0f;
    if (!isUsable && IsFirst(told, actor)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Error(LogNetGame,
                   "Actor #{Slot} of {Type} has a {Setting} of {Value}, which is not a number "
                   "above 0; it keeps the one before",
                   actor.slot, type ? NetTypeName(type.Value()) : StringView("an unknown type"),
                   what, value);
    }

    return isUsable;
}

void NetInterestSource::ApplySettings(ObjectHandle actor, NetObjectId object,
                                      const ActorReplication& settings, bool isNew) noexcept {
    SetRange(actor, object, settings, isNew);
    SetSchedule(actor, object, settings);
    replication_.Interest().SetRequiresCell(object.Index(), settings.requireLoadedCell);
}

void NetInterestSource::SetRange(ObjectHandle actor, NetObjectId object,
                                 const ActorReplication& settings, bool isNew) noexcept {
    float range = settings.cullDistance;
    if (!CheckSetting(actor, range, "cull distance", toldRange_)) {
        if (!isNew) {
            return;
        }

        range = ActorReplication{}.cullDistance;
    }

    // 딸린 것의 값은 복제하려고 정한 것이 아니므로 다른 것의 묶음을 넓히지 않는다.
    replication_.Interest().SetRange(object.Index(), range, !replication_.IsCompanion(object));
}

void NetInterestSource::SetSchedule(ObjectHandle actor, NetObjectId object,
                                    const ActorReplication& settings) noexcept {
    // 새로 등록한 것의 앞의 값은 기본값이다.
    NetObjectSchedule schedule = replication_.ScheduleOf(object);
    if (CheckSetting(actor, settings.priority, "priority", toldPriority_)) {
        schedule.priority = settings.priority;
    }

    schedule.minInterval = settings.minInterval != 0 ? settings.minInterval : uint8{1};
    schedule.usesDistance = settings.distanceInterval;
    (void)replication_.SetSchedule(object, schedule); // 옛 번호면 할 것이 없다
}

void NetInterestSource::MarkUngrouped() noexcept {
    replication_.Interest().VisitUngrouped(
        [this](uint32 index) noexcept { world_.MarkActorMoved(ActorAt(index)); });
}

NetObjectId NetInterestSource::Climb(ObjectHandle& component) const noexcept {
    using namespace net_interest_source_detail;
    // 절대 위치인 것은 부모를 따라가지 않는다. component의 부모에는 고리가 없어 끝난다.
    for (Anchor anchor = AnchorOf(world_, component); !anchor.parent.IsNull() && !anchor.isAbsolute;
         anchor = AnchorOf(world_, anchor.parent)) {
        const ObjectHandle owner = world_.GetOwningActor(anchor.parent);
        if (anchor.parent != RootOf(world_, owner)) {
            continue; // 그 Actor가 거꾸로 이쪽에 붙어 있을 수 있다
        }

        component = anchor.parent;
        const NetObjectId above = replication_.Find(owner);
        return replication_.IsCompanion(above) ? NetObjectId{} : above;
    }

    return NetObjectId{};
}

uint32 NetInterestSource::FindRoot(ObjectHandle actor, NetObjectId object) const noexcept {
    uint32 root = object.Index();
    ObjectHandle component = RootOf(world_, actor);
    for (NetObjectId above = Climb(component); IsSpatial(above); above = Climb(component)) {
        root = above.Index();
    }

    return root;
}

bool NetInterestSource::IsJudge(NetObjectId object) const noexcept {
    return !object.IsNull() && replication_.JudgeOf(object) == object;
}

NetInterestSource::Followed NetInterestSource::Follow(uint32 index, uint32 root) noexcept {
    NetInterest& interest = replication_.Interest();
    Followed followed;
    if (root != index && interest.RootOf(root) != root) {
        interest.SetRoot(root, root);
        followed.newRoot = ActorAt(root);
    }

    followed.isChanged = interest.RootOf(index) != root;
    interest.SetRoot(index, root);
    return followed;
}

NetInterestSource::Followed NetInterestSource::FollowRoot(ObjectHandle actor,
                                                          NetObjectId object) noexcept {
    if (replication_.FilterOf(object) == NetObjectFilter::Custom) {
        // 스스로 정하게 됐으면 자리를 기다린다. 움직인 것이라서 불렀으므로 NoteMoved가 준다.
        ObjectHandle component = RootOf(world_, actor);
        return {.isChanged = replication_.FollowJudgement(object, Climb(component))};
    }

    if (!IsSpatial(object)) {
        return {};
    }

    return Follow(object.Index(), FindRoot(actor, object));
}

bool NetInterestSource::IsFollowing(ObjectHandle actor, NetObjectId object) const noexcept {
    if (replication_.FilterOf(object) == NetObjectFilter::Custom) {
        ObjectHandle component = RootOf(world_, actor);
        return replication_.JudgeOf(object) == replication_.JudgeUnder(object, Climb(component));
    }

    return !IsSpatial(object) ||
           replication_.Interest().RootOf(object.Index()) == FindRoot(actor, object);
}

NetInterestSource::Followed NetInterestSource::FollowLeader(NetObjectId object,
                                                            NetObjectId leader) noexcept {
    if (!IsSpatial(object)) {
        return {};
    }

    // 이끄는 것이 Spatial이 아니면 묶음이 없다.
    const uint32 root = replication_.Interest().RootOf(leader.Index());
    return root != 0 ? Follow(object.Index(), root) : Followed{};
}

bool NetInterestSource::IsFollowingLeader(NetObjectId object, NetObjectId leader) const noexcept {
    const uint32 root = IsSpatial(object) ? replication_.Interest().RootOf(leader.Index()) : 0;
    return root == 0 || replication_.Interest().RootOf(object.Index()) == root;
}

bool NetInterestSource::NeedsParentMoves(ObjectHandle actor, NetObjectId object) const noexcept {
    using namespace net_interest_source_detail;
    const bool isJudge = IsJudge(object);
    if (!IsSpatial(object) && !isJudge) {
        return false;
    }

    const Anchor anchor = AnchorOf(world_, RootOf(world_, actor));
    if (anchor.parent.IsNull() || anchor.isAbsolute) {
        return false;
    }

    const uint32 root = isJudge ? 0 : replication_.Interest().RootOf(object.Index());
    if (root == 0 || root == object.Index()) {
        return true;
    }

    // 부모의 루트는 그대로인데 그 component만 움직일 수 있다. 딸린 것의 거리는 쓰지 않는다.
    return !replication_.IsCompanion(object) &&
           anchor.parent != RootOf(world_, world_.GetOwningActor(anchor.parent));
}

Result<Vec3d> NetInterestSource::PlaceOf(ObjectHandle actor, const Vec3d* known) const noexcept {
    return known != nullptr ? Result<Vec3d>::Success(*known)
                            : net_interest_source_detail::PlaceOf(world_, actor);
}

void NetInterestSource::Place(ObjectHandle actor, uint32 index, bool isTeleport,
                              const Vec3d* known) noexcept {
    NetInterest& interest = replication_.Interest();
    const bool isPlaced = interest.HasPlace(index);
    membersRead_ += interest.RootOf(index) != index ? 1 : 0;
    const auto place = PlaceOf(actor, known);
    if (place && interest.SetPlace(index, place.Value(), isTeleport)) {
        return;
    }

    if (isPlaced && !place) {
        return; // 루트를 잃었다. 마지막 자리에 있는 것으로 본다
    }

    if (isPlaced) {
        TellLost(actor);
    } else if (interest.RootOf(index) == index && IsFirst(toldEverywhere_, actor)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Warning(LogNetGame,
                     "Actor #{Slot} of {Type} replicates by distance but has no place, so every "
                     "connection receives it. Give it a root component or set its filter to "
                     "Always",
                     actor.slot, type ? NetTypeName(type.Value()) : StringView("an unknown type"));
    }
}

void NetInterestSource::TellLost(ObjectHandle actor) noexcept {
    if (IsFirst(toldLost_, actor)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Error(LogNetGame,
                   "Actor #{Slot} of {Type} moved to a place that is not finite; its distance to "
                   "players is measured from its last place",
                   actor.slot, type ? NetTypeName(type.Value()) : StringView("an unknown type"));
    }
}

void NetInterestSource::PlaceCustom(ObjectHandle actor, NetObjectId object, bool isTeleport,
                                    const Vec3d* known) noexcept {
    const auto place = PlaceOf(actor, known);
    if (place && !place.Value().IsFinite() && IsFirst(toldLost_, actor)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Error(LogNetGame,
                   "Actor #{Slot} of {Type} moved to a place that is not finite; its filter is "
                   "asked with its last place",
                   actor.slot, type ? NetTypeName(type.Value()) : StringView("an unknown type"));
    }

    replication_.NotePlace(object, place ? &place.Value() : nullptr, isTeleport);
}

void NetInterestSource::NoteMoved(const MovedActor& moved, NetObjectId object,
                                  const Vec3d* known) noexcept {
    if (IsJudge(object)) {
        PlaceCustom(moved.actor, object, moved.teleported, known);
        return;
    }

    if (!IsSpatial(object)) {
        return;
    }

    NetInterest& interest = replication_.Interest();
    const uint32 index = object.Index();
    const uint32 root = interest.RootOf(index);
    if (root != 0 && root != index && !replication_.IsCompanion(object)) {
        // 뿌리에 대한 자리가 바뀌었을 수 있다. Finish가 묶음 전체를 다시 재며 이것도 읽는다.
        interest.NoteMemberMoved(index);
        return;
    }

    // 딸린 것의 거리는 재지 않으므로 Finish가 읽지 않는다.
    Place(moved.actor, index, moved.teleported, known);
    if (interest.HasMembers(index)) {
        // 뿌리가 커지면 붙은 것이 모두 멀어진다. 그것들에는 이동이 적히지 않는다.
        interest.NoteScale(index, net_interest_source_detail::ScaleOf(world_, moved.actor));
    }
}

void NetInterestSource::Finish() noexcept {
    NetInterest& interest = replication_.Interest();
    // 뿌리가 되는 길은 대개 그 Actor를 움직인 것으로도 적는다. 적지 않는 길이 생겨도 옛 자리로
    // 판정하지 않게 다시 적는다.
    interest.VisitNewRoots(
        [this](uint32 root) noexcept { Place(ActorAt(root), root, false, nullptr); });

    constexpr uint32 BatchSize = BorrowBatch<Actor>::MaxCount;
    uint32 members[BatchSize];
    uint32 roots[BatchSize];
    uint32 count = 0;
    Hub hub;
    const auto measure = [&]() noexcept {
        Measure(Span<const uint32>(members, count), Span<const uint32>(roots, count), hub);
        count = 0;
    };
    interest.VisitStale([&](uint32 member, uint32 root) noexcept {
        if (replication_.IsCompanion(replication_.IdAt(member))) {
            return;
        }

        members[count] = member;
        roots[count] = root;
        if (++count == BatchSize) {
            measure();
        }
    });
    measure();

    replication_.VisitStaleCells([this](uint32 root) noexcept { FindCells(root); });
}

void NetInterestSource::Measure(Span<const uint32> members, Span<const uint32> roots,
                                Hub& hub) noexcept {
    constexpr uint32 BatchSize = BorrowBatch<Actor>::MaxCount;
    const auto count = static_cast<uint32>(members.Size());
    ObjectHandle actors[BatchSize];
    ObjectHandle components[BatchSize];
    BorrowBatch<Actor> owners;
    BorrowBatch<SceneComponent> scenes;
    const ObjectAccessContext access = world_.Access();
    // 빌린 주소는 이 문맥에서만 쓴다.
    const ObjectAccessScope scope(access);
    for (uint32 index = 0; index < count; ++index) {
        actors[index] = ActorAt(members[index]);
    }

    ObjectRegistry& objects = world_.Objects();
    bool isBorrowed =
        readsAtOnce_ &&
        objects.ResolveMany(access, Span<const ObjectHandle>(actors, count), owners).IsOk();
    for (uint32 index = 0; isBorrowed && index < count; ++index) {
        const Actor* const owner = owners.At(index);
        components[index] = owner != nullptr ? owner->RootComponent() : ObjectHandle{};
    }

    isBorrowed =
        isBorrowed &&
        objects.ResolveMany(access, Span<const ObjectHandle>(components, count), scenes).IsOk();
    const uint64 marks = world_.MoveMarks();
    for (uint32 index = 0; index < count; ++index) {
        if (hub.root != roots[index]) {
            hub.root = roots[index];
            const ObjectHandle actor = ActorAt(hub.root);
            const auto center = net_interest_source_detail::PlaceOf(world_, actor);
            hub.center = center ? Optional<Vec3d>(center.Value()) : Optional<Vec3d>();
            replication_.Interest().NoteScale(hub.root,
                                              net_interest_source_detail::ScaleOf(world_, actor));
        }

        // 자리를 읽다가 부모의 GetSocketTransform에서 게임이 뒤의 것의 루트를 바꾸거나 없앨 수
        // 있다. 그러면 거기서부터 하나씩 다시 찾는다.
        isBorrowed = isBorrowed && world_.MoveMarks() == marks;
        ++membersRead_;
        Optional<Vec3d> place;
        if (!isBorrowed) {
            const auto read = net_interest_source_detail::PlaceOf(world_, actors[index]);
            place = read ? Optional<Vec3d>(read.Value()) : Optional<Vec3d>();
        } else if (const SceneComponent* const scene = scenes.At(index); scene != nullptr) {
            place = scene->WorldLocation();
        }

        MeasureMember(actors[index], members[index], place, hub);
    }
}

void NetInterestSource::MeasureMember(ObjectHandle actor, uint32 member,
                                      const Optional<Vec3d>& place, const Hub& hub) noexcept {
    if (!place) {
        return; // 루트를 잃었다. 마지막 자리와 거리를 둔다
    }

    NetInterest& interest = replication_.Interest();
    if (!interest.SetPlace(member, *place, false) && interest.HasPlace(member)) {
        TellLost(actor);
    }

    if (!hub.center) {
        return;
    }

    const double offset = Distance(*place, *hub.center);
    if (math::IsFinite(offset)) {
        interest.SetOffset(member, offset);
    } else {
        // 유한한 자리로 돌아올 때까지 패스마다 다시 잰다.
        world_.MarkActorMoved(actor);
    }
}

void NetInterestSource::FindCells(uint32 root) noexcept {
    // World에서 다시 읽지 않는다. 판정이 쓰는 자리와 같아야 한다.
    const Vec3d& place = replication_.Interest().PlaceOf(root);
    cellLevels_.Clear();
    cells_.Clear();
    if (!world_.AppendStreamingCellLevels(place, cellLevels_) ||
        !cells_.TryEnsureCapacity(cellLevels_.Size())) {
        return;
    }

    for (const ObjectHandle level : cellLevels_) {
        // 등록하지 않은 레벨은 아무도 보고할 수 없으므로 세지 않는다. 등록하면 다시 찾는다.
        const NetServerLevelId id = replication_.Levels().Find(world_.GetLevelNetKey(level));
        if (!id.IsNull()) {
            (void)cells_.TryPushBack(id);
        }
    }

    (void)replication_.SetCells(root, cells_.View());
}

} // namespace rocks::net
