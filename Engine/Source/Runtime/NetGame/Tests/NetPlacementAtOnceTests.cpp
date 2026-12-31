#include "NetInterestTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 붙지 않은 Actor와, 붙은 곳이 그대로인 component의 이동은 한 번에 읽고 쓴다(Docs/Design/
// GameNetworking 7.34·7.48절). 한 단계씩 읽는 길과 언제나 같은 값, 같은 자리, 같은 byte여야 한다.
namespace rocks::net::test::net_placement_at_once_tests_file {

namespace {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;

constexpr uint32 ActorCount = 9;

struct Values {
    NetPlacement placement;
    Vec3d velocity;
};

Values ValuesOf(ServerWorld& server, ObjectHandle actor) noexcept {
    const NetWorldReplication& replication = *server.replication;
    const ObjectHandle transform =
        server.replication->Placements().TransformOf(replication.Replication().Find(actor));
    auto read = server.world->With<NetTransform>(transform, [](NetTransform& value) noexcept {
        return Values{.placement = value.Placement(), .velocity = value.Velocity()};
    });
    CHECK(read);
    return read ? read.Value() : Values{};
}

// component의 상태 객체에 쓴 것이다. 복제하지 않으면 빈 것이다.
struct PartValues {
    NetPlacement placement;
    NetComponentShown shown;
    bool isShared = false;
};

PartValues PartValuesOf(ServerWorld& server, ObjectHandle component) noexcept {
    const ObjectHandle state = server.replication->Components().StateOf(component);
    if (state.IsNull()) {
        return {};
    }

    auto read = server.world->With<NetComponentState>(state, [](NetComponentState& value) noexcept {
        return PartValues{.placement = value.Placement(), .shown = value.Shown(), .isShared = true};
    });
    CHECK(read);
    return read ? read.Value() : PartValues{};
}

// 같은 일을 겪는 World 둘 가운데 하나다. 네트워킹의 할당기는 스레드에 하나이므로, 일할 때마다 이쪽
// 것으로 바꾼다. 아니면 나중에 만든 쪽의 메모리를 쓴다.
struct Side {
    explicit Side(bool atOnce) noexcept : actors(bed.server.allocator) {
        bed.server.replication->SetReadsAtOnce(atOnce);
        for (uint32 index = 0; index < ActorCount; ++index) {
            REQUIRE(actors.TryPushBack(Add(index)));
        }

        auto added = bed.server.Server().AddGroup("Red");
        REQUIRE(added);
        group = added.Value();
        REQUIRE(bed.server.Server().SetGroupMember(group, bed.here, true));
    }

    // index에 따라 거리로 거르는 것, 필터에 이름이 없어 아무에게도 안 가는 것, 모두에게 가는
    // 것이다.
    ObjectHandle Add(uint32 index) noexcept {
        const ObjectHandle actor = bed.Spawn(200.0 * index, false);
        bed.SetRange(actor, static_cast<float>(Range));
        CHECK(bed.server.SetFilter(actor, index % 3 == 0   ? NetFilterKind::Always
                                          : index % 5 == 4 ? NetFilterKind::Custom
                                                           : NetFilterKind::Spatial));
        CHECK(bed.server.SetReplicated(actor, true));
        return actor;
    }

    World& Of() noexcept {
        return bed.world;
    }

    uint64 WrittenAtOnce() noexcept {
        return bed.server.replication->Placements().WrittenAtOnce();
    }

    uint64 PartsWrittenAtOnce() noexcept {
        return bed.server.replication->Components().WrittenAtOnce();
    }

    uint64 FollowsSkipped() noexcept {
        return bed.server.replication->FollowsSkipped();
    }

    void Pass() noexcept {
        const ScopedNetAllocatorOverride memory(bed.server.failing);
        bed.Pass();
    }

    // 패킷 하나를 쓰고, arrives면 도착하고 아니면 잃은 것으로 한다. 쓴 byte 수다.
    usize Deliver(uint32 connection, bool arrives, Span<uint8> body) noexcept {
        const ScopedNetAllocatorOverride memory(bed.server.failing);
        NetPacketWriter packet(body, 64);
        CHECK(!bed.server.replication->WriteState(connection, packet));
        NetPacketFate fate;
        fate.number = ++packets;
        fate.delivered = arrives;
        fate.eliciting = true;
        fate.items = packet.Items();
        bed.server.Server().OnPacketFate(connection, fate);
        return packet.Body().Size();
    }

    RangeBed bed;
    Array<ObjectHandle> actors;
    NetGroupId group;
    uint64 packets = 0;
};

// 두 World에 똑같이 하는 일 하나다.
struct Step {
    uint32 kind = 0;
    uint32 actor = 0;
    uint32 other = 0;
    Vec3d place;
    double turn = 0.0;
    bool on = false;
    bool more = false;
};

Step PickStep(RandomStream& random) noexcept {
    const auto pick = [&random](uint32 count) noexcept { return random.NextUInt32Below(count); };
    Step step;
    step.kind = pick(41);
    step.actor = pick(ActorCount);
    step.other = pick(ActorCount);
    step.place = Vec3d(pick(4'000) + 0.25, pick(4'000), pick(50));
    step.turn = 11.0 * pick(33);
    step.on = pick(2) == 0;
    step.more = pick(2) == 0;
    return step;
}

template <typename Fn>
void Change(World& world, ObjectHandle component, Fn&& fn) noexcept {
    // 고리가 되는 붙이기처럼 거절되는 것도 있다. 두 World가 똑같이 거절한다.
    (void)world.With<SceneComponent>(component, static_cast<Fn&&>(fn));
}

void Apply(Side& side, const Step& step) noexcept {
    const ScopedNetAllocatorOverride memory(side.bed.server.failing);
    World& world = side.Of();
    const ObjectHandle actor = side.actors[step.actor];
    const ObjectHandle other = side.actors[step.other];
    const ObjectHandle root = RootOf(world, actor);
    switch (step.kind) {
    case 0:
    case 1:
        Change(world, root, [&](SceneComponent& scene) noexcept {
            return scene.AttachTo(step.on ? RootOf(world, other) : ArmOf(world, other),
                                  step.more ? AttachmentRules::KeepRelativeTransform()
                                            : AttachmentRules::KeepWorldTransform(),
                                  step.more ? StringView("Grip") : StringView());
        });
        break;
    case 2:
    case 3:
    case 4:
        Change(world, root, [](SceneComponent& scene) noexcept {
            return scene.Detach(AttachmentRule::KeepWorld);
        });
        break;
    case 5:
        TeleportActor(world, actor, step.place);
        break;
    case 6:
        world.MarkActorMoved(actor, true);
        break;
    case 7:
        Change(world, root, [&](SceneComponent& scene) noexcept {
            return scene.SetAbsolute(step.on, step.more, false);
        });
        break;
    case 8:
    case 9:
        Change(world, root, [&](SceneComponent& scene) noexcept {
            const double scale = step.on ? 1.0 : 0.5;
            return scene.SetRelativeScale(Vec3d(scale, step.more ? 2.0 : scale, scale));
        });
        break;
    case 10:
    case 11:
        Change(world, root, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeRotation(
                Rotator<double>(0.5 * step.turn, step.turn, 0.0).ToQuaternion());
        });
        break;
    case 12:
    case 13:
        Change(world, root, [&](SceneComponent& scene) noexcept {
            scene.SetComponentVelocity(step.on ? step.place : Vec3d());
        });
        break;
    case 14:
        (void)world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetReplicateTransform(step.on); });
        break;
    case 15:
        // 루트를 바꾼다. 앞의 루트가 새 루트에 붙어 있게 된다.
        (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
            return value.SetRootComponent(step.on ? BaseOf(world, actor) : ArmOf(world, actor));
        });
        break;
    case 16:
        (void)side.bed.server.SetFilter(actor,
                                        step.on ? NetFilterKind::Spatial : NetFilterKind::Always);
        break;
    // Actor의 설정을 거치지 않고 받는 연결을 바꾼다. 거기에 붙은 것은 가만히 있어도 바뀐다.
    case 17:
        (void)side.bed.server.Server().SetObjectGroup(side.bed.server.Find(actor),
                                                      step.on ? side.group : NetGroupId{});
        break;
    case 18:
        (void)side.bed.server.Server().SetObjectFilterData(side.bed.server.Find(actor),
                                                           step.on ? 1 : 0);
        break;
    case 19:
        (void)side.bed.server.Server().SetOwner(side.bed.server.Find(actor), step.on ? 0
                                                                             : step.more
                                                                                 ? side.bed.here
                                                                                 : side.bed.there);
        break;
    case 20:
    case 21:
        (void)side.bed.server.Server().SetFilter(side.bed.server.Find(actor),
                                                 step.kind == 20 ? NetObjectFilter::Custom
                                                 : step.on       ? NetObjectFilter::OwnerOnly
                                                                 : NetObjectFilter::Spatial,
                                                 step.more);
        break;
    case 22:
    case 23:
        FlagComponent(world, step.more ? MountOf(world, actor) : ArmOf(world, actor), step.on);
        break;
    case 24:
    case 25:
        MoveComponent(world, step.more ? MountOf(world, actor) : ArmOf(world, actor), step.place);
        break;
    case 26:
        Change(world, step.more ? MountOf(world, actor) : ArmOf(world, actor),
               [&](SceneComponent& scene) noexcept {
                   return scene.AttachTo(step.on ? RootOf(world, other) : BaseOf(world, actor),
                                         AttachmentRules::KeepRelativeTransform(),
                                         step.place.z < 25.0 ? StringView("Grip") : StringView());
               });
        break;
    case 27:
        // 다른 Actor 아래에서, 루트 앞에 있는 component의 플래그다.
        Change(world, step.more ? BaseOf(world, actor) : ArmOf(world, actor),
               [&](SceneComponent& scene) noexcept {
                   return scene.SetAbsolute(step.on, false, false);
               });
        break;
    case 28:
        // 복제를 껐다 바로 켠다. 새 번호로 다시 등록한다.
        CHECK((side.bed.server.Stop(actor, step.on) && side.bed.server.SetReplicated(actor, true)));
        break;
    case 29:
        // 없애고 같은 자리에 새로 만든다. 붙어 있던 것은 떨어진다.
        CHECK(world.DestroyActor(actor));
        side.actors[step.actor] = side.Add(step.actor);
        break;
    case 30:
        Change(
            world, step.more ? MountOf(world, actor) : ArmOf(world, actor),
            [&](SceneComponent& scene) noexcept { return scene.SetReplicateTransform(step.on); });
        break;
    case 31:
        Change(world, step.more ? MountOf(world, actor) : ArmOf(world, actor),
               [&](SceneComponent& scene) noexcept { scene.SetHiddenInGame(step.on); });
        break;
    case 32:
        world.MarkComponentMoved(
            MovedComponent{.component = step.more ? MountOf(world, actor) : ArmOf(world, actor),
                           .teleported = true});
        break;
    default:
        if (!root.IsNull()) {
            MoveActor(world, actor, step.place);
        }

        break;
    }
}

// 자리에 적힌 부모와 부분과 socket이 이쪽의 무엇인지다. handle과 이름은 World마다 다르므로 그대로
// 견주지 못한다.
struct Owner {
    uint32 actor = 0; // 자리에 1을 더한 값이다. 0이면 없다
    uint32 part = 0;
    bool hasSocket = false; // 이름은 "Grip" 하나다

    bool operator==(const Owner&) const noexcept = default;
};

Owner TakeOwner(Side& side, NetPlacement& placement) noexcept {
    Owner owner;
    for (uint32 number = 0; number < ActorCount; ++number) {
        const ObjectHandle actor = side.actors[number];
        if (placement.parent.Handle() != actor) {
            continue;
        }

        owner.actor = number + 1;
        const ObjectHandle part = placement.part.Handle();
        owner.part = part.IsNull()                      ? 0
                     : part == ArmOf(side.Of(), actor)  ? 1
                     : part == BaseOf(side.Of(), actor) ? 2
                                                        : 3;
    }

    // 모르는 것을 가리키면 같다고 하지 않는다.
    CHECK((owner.actor != 0) == !placement.parent.Handle().IsNull() && owner.part != 3);
    owner.hasSocket = placement.socket != Name{};
    placement.parent = {};
    placement.part = {};
    placement.socket = {};
    return owner;
}

// number째 Actor의 component가 상태 객체에 쓴 것이 같은지다. 다르면 자리도 적는다.
bool HasSameParts(Side& left, Side& right, uint32 number) noexcept {
    const auto partOf = [number](Side& side, uint32 part) noexcept {
        const ObjectHandle actor = side.actors[number];
        return part == 0   ? BaseOf(side.Of(), actor)
               : part == 1 ? ArmOf(side.Of(), actor)
                           : MountOf(side.Of(), actor);
    };
    for (uint32 part = 0; part < 3; ++part) {
        PartValues one = PartValuesOf(left.bed.server, partOf(left, part));
        PartValues two = PartValuesOf(right.bed.server, partOf(right, part));
        const Owner first = TakeOwner(left, one.placement);
        const Owner second = TakeOwner(right, two.placement);
        if (one.isShared != two.isShared || !(one.shown == two.shown) || !(first == second) ||
            !(one.placement == two.placement)) {
            printf("    part %u: mode %u/%u owner %u.%u/%u.%u at %.17g %.17g %.17g and %.17g %.17g "
                   "%.17g\n",
                   part, static_cast<uint32>(one.placement.mode),
                   static_cast<uint32>(two.placement.mode), first.actor, first.part, second.actor,
                   second.part, one.placement.location.x, one.placement.location.y,
                   one.placement.location.z, two.placement.location.x, two.placement.location.y,
                   two.placement.location.z);
            return false;
        }
    }

    return true;
}

bool IsSame(Side& left, Side& right, uint32 number) noexcept {
    Values one = ValuesOf(left.bed.server, left.actors[number]);
    Values two = ValuesOf(right.bed.server, right.actors[number]);
    const Owner first = TakeOwner(left, one.placement);
    const Owner second = TakeOwner(right, two.placement);
    const uint32 index = left.bed.server.Find(left.actors[number]).Index();
    NetInterest& stepped = left.bed.Interest();
    NetInterest& atOnce = right.bed.Interest();
    const bool isPlaced = stepped.HasPlace(index);
    const bool isRoot = stepped.RootOf(index) == index;
    return HasSameParts(left, right, number) &&
           right.bed.server.Find(right.actors[number]).Index() == index && first == second &&
           one.placement == two.placement && one.velocity == two.velocity &&
           isPlaced == atOnce.HasPlace(index) && stepped.RootOf(index) == atOnce.RootOf(index) &&
           (!isPlaced || stepped.PlaceOf(index) == atOnce.PlaceOf(index)) &&
           (!isRoot || stepped.ReachOf(index) == atOnce.ReachOf(index));
}

void Print(Side& side, uint32 number) noexcept {
    Values values = ValuesOf(side.bed.server, side.actors[number]);
    const Owner owner = TakeOwner(side, values.placement);
    const NetPlacement& at = values.placement;
    NetInterest& interest = side.bed.Interest();
    const uint32 index = side.bed.server.Find(side.actors[number]).Index();
    const Vec3d place = interest.HasPlace(index) ? interest.PlaceOf(index) : Vec3d();
    printf("    mode %u absolute %u follows %u teleports %u owner %u/%u\n",
           static_cast<uint32>(at.mode), static_cast<uint32>(at.absolute),
           static_cast<uint32>(at.follows), static_cast<uint32>(at.teleports), owner.actor,
           owner.part);
    printf("    target %u declared %u welded %u socket %u\n", static_cast<uint32>(at.target),
           static_cast<uint32>(at.declared), at.welded ? 1U : 0U, owner.hasSocket ? 1U : 0U);
    printf("    location %.17g %.17g %.17g rotation %.17g %.17g %.17g %.17g\n", at.location.x,
           at.location.y, at.location.z, at.rotation.x, at.rotation.y, at.rotation.z,
           at.rotation.w);
    printf("    scale %.17g %.17g %.17g velocity %.17g %.17g %.17g\n", at.scale.x, at.scale.y,
           at.scale.z, values.velocity.x, values.velocity.y, values.velocity.z);
    printf("    index %u root %u placed %u at %.17g %.17g %.17g\n", index, interest.RootOf(index),
           interest.HasPlace(index) ? 1U : 0U, place.x, place.y, place.z);
}

// 움직이지 않은 것도 패스마다 모두 다시 정하게 한다. 이것과 다르면 다시 정하라고 적는 곳이 빠진
// 것이다.
void RecheckAll(Side& side) noexcept {
    for (const ObjectHandle actor : side.actors) {
        side.Of().MarkActorMoved(actor);
        for (const ObjectHandle part :
             {ArmOf(side.Of(), actor), MountOf(side.Of(), actor), BaseOf(side.Of(), actor)}) {
            side.Of().MarkComponentMoved(part);
        }
    }
}

// 다시 정한 것과 붙은 곳과 묶음과 판정이 같은지다. 거리에 쓰는 자리는 스스로 움직일 때만 맞추면
// 되는 것이 있어 견주지 않는다.
bool HasSameLinks(Side& left, Side& right, uint32 number) noexcept {
    Values one = ValuesOf(left.bed.server, left.actors[number]);
    Values two = ValuesOf(right.bed.server, right.actors[number]);
    const Owner first = TakeOwner(left, one.placement);
    const Owner second = TakeOwner(right, two.placement);
    const NetObjectId id = left.bed.server.Find(left.actors[number]);
    const NetServerReplication& marked = left.bed.server.Server();
    const NetServerReplication& whole = right.bed.server.Server();
    return HasSameParts(left, right, number) &&
           right.bed.server.Find(right.actors[number]).Index() == id.Index() && first == second &&
           one.placement == two.placement && one.velocity == two.velocity &&
           marked.Interest().RootOf(id.Index()) == whole.Interest().RootOf(id.Index()) &&
           marked.JudgeOf(id).Index() ==
               whole.JudgeOf(right.bed.server.Find(right.actors[number])).Index();
}

} // namespace

TEST(NetPlacementAtOnce_WritesWhatTheStepsWrite) {
    uint64 atOnce = 0;
    uint64 parts = 0;
    uint64 skipped = 0;
    uint64 bytes = 0;
    for (uint32 seed = 1; seed <= 24; ++seed) {
        RandomStream random(seed);
        Side fast(true);
        Side slow(false);
        bool same = true;
        for (uint32 pass = 0; pass < 120 && same; ++pass) {
            for (uint32 count = random.NextUInt32Below(6); count != 0; --count) {
                const Step step = PickStep(random);
                Apply(fast, step);
                Apply(slow, step);
            }

            fast.Pass();
            slow.Pass();
            for (uint32 number = 0; number < ActorCount; ++number) {
                if (!IsSame(fast, slow, number)) {
                    printf("  seed %u pass %u: actor %u differs\n", seed, pass, number);
                    Print(fast, number);
                    Print(slow, number);
                    same = false;
                }
            }

            const bool hadSameValues = same;

            const bool arrives = random.NextUInt32Below(4) != 0;
            for (const uint32 connection : {fast.bed.here, fast.bed.there}) {
                uint8 left[NetMaxBodyBytes]{};
                uint8 right[NetMaxBodyBytes]{};
                const usize written = fast.Deliver(connection, arrives, Span<uint8>(left));
                same = slow.Deliver(connection, arrives, Span<uint8>(right)) == written && same;
                for (usize at = 0; at < written; ++at) {
                    same = left[at] == right[at] && same;
                }

                bytes += written;
            }

            if (hadSameValues && !same) {
                printf("  seed %u pass %u: the packets differ\n", seed, pass);
            }
        }

        CHECK(same);
        CHECK((slow.WrittenAtOnce() == 0 && slow.PartsWrittenAtOnce() == 0 &&
               slow.FollowsSkipped() == 0));
        atOnce += fast.WrittenAtOnce();
        parts += fast.PartsWrittenAtOnce();
        skipped += fast.FollowsSkipped();
    }

    // 빠른 길을 정말 지났다.
    CHECK((atOnce > 1'000 && parts > 100 && skipped > 1'000 && bytes > 10'000));
}

// 바뀐 것만 다시 정한 결과는 모두 다시 정한 것과 같다.
TEST(NetPlacementAtOnce_NothingIsLeftBehind) {
    for (uint32 seed = 101; seed <= 124; ++seed) {
        RandomStream random(seed);
        Side marked(true);
        Side whole(false);
        bool same = true;
        for (uint32 pass = 0; pass < 120 && same; ++pass) {
            for (uint32 count = random.NextUInt32Below(4); count != 0; --count) {
                const Step step = PickStep(random);
                Apply(marked, step);
                Apply(whole, step);
            }

            RecheckAll(whole);
            marked.Pass();
            whole.Pass();
            for (uint32 number = 0; number < ActorCount; ++number) {
                if (!HasSameLinks(marked, whole, number)) {
                    printf("  seed %u pass %u: actor %u differs\n", seed, pass, number);
                    Print(marked, number);
                    Print(whole, number);
                    same = false;
                }
            }
        }

        CHECK(same);
    }
}

// 처음 놓는 것, 붙은 것, 순간이동은 한 단계씩 쓴다. 떼면 돌아온다.
TEST(NetPlacementAtOnce_OnlyPlainMovesGoThisWay) {
    RangeBed bed;
    NetPlacementWriter& placements = bed.server.replication->Placements();
    const ObjectHandle mover = bed.Spawn(0.0);
    const ObjectHandle other = bed.Spawn(100.0);
    bed.Pass(2);
    const uint64 before = placements.WrittenAtOnce();
    const auto wrote = [&](uint64 from) noexcept { return placements.WrittenAtOnce() - from; };
    MoveActor(bed.world, mover, Vec3d(10.0, 0.0, 0.0));
    bed.Pass();
    CHECK(wrote(before) == 1);
    CHECK(ValuesOf(bed.server, mover).placement.location == Vec3d(10.0, 0.0, 0.0));

    const uint8 teleports = ValuesOf(bed.server, mover).placement.teleports;
    TeleportActor(bed.world, mover, Vec3d(20.0, 0.0, 0.0));
    bed.Pass();
    CHECK(wrote(before) == 1);
    CHECK(ValuesOf(bed.server, mover).placement.teleports == NetPlacement::NextCount(teleports));

    AttachActor(bed.world, mover, RootOf(bed.world, other));
    bed.Pass();
    CHECK(wrote(before) == 1);
    CHECK(ValuesOf(bed.server, mover).placement.mode == NetPlacementMode::Attached);

    DetachActor(bed.world, mover);
    bed.Pass();
    const uint64 loose = placements.WrittenAtOnce();
    CHECK(ValuesOf(bed.server, mover).placement.mode == NetPlacementMode::World);
    MoveActor(bed.world, mover, Vec3d(30.0, 0.0, 0.0));
    bed.Pass();
    CHECK(wrote(loose) == 1);
}

// 움직이기만 한 것은 묶음을 다시 찾지 않는다. 붙은 채로 움직인 것도, 속도를 바꾼 것과 속도 때문에
// 다시 읽는 것도 그렇다. 막 붙었거나 막 뗀 것은 다시 찾는다.
TEST(NetPlacementAtOnce_PlainMovesKeepTheirGroup) {
    RangeBed bed;
    const ObjectHandle mover = bed.Spawn(0.0);
    const ObjectHandle other = bed.Spawn(100.0);
    const ObjectHandle judge = bed.Spawn(200.0, false);
    const ObjectHandle lead = bed.Spawn(300.0, false);
    for (const ObjectHandle actor : {judge, lead}) {
        REQUIRE((bed.server.SetFilter(actor, NetFilterKind::Custom) &&
                 bed.server.SetReplicated(actor, true)));
    }

    bed.Pass(2);
    uint64 seen = bed.server.replication->FollowsSkipped();
    const auto skipped = [&]() noexcept {
        bed.Pass();
        const uint64 now = bed.server.replication->FollowsSkipped();
        const uint64 since = now - seen;
        seen = now;
        return since;
    };
    double speed = 0.0;
    const auto accelerate = [&](ObjectHandle actor) noexcept {
        speed += 1.0;
        CHECK(bed.world.With<SceneComponent>(RootOf(bed.world, actor),
                                             [&](SceneComponent& scene) noexcept {
                                                 scene.SetComponentVelocity(Vec3d(speed, 0.0, 0.0));
                                             }));
    };
    CHECK(skipped() == 0);
    MoveActor(bed.world, mover, Vec3d(10.0, 0.0, 0.0));
    MoveActor(bed.world, judge, Vec3d(210.0, 0.0, 0.0));
    CHECK(skipped() == 2);
    for (uint32 pass = 0; pass < 3; ++pass) {
        accelerate(mover);
        CHECK(skipped() == 1);
    }

    CHECK(skipped() == 1); // 아직 움직이는 중이다
    CHECK(bed.world.With<SceneComponent>(
        RootOf(bed.world, mover),
        [](SceneComponent& scene) noexcept { scene.SetComponentVelocity(Vec3d()); }));
    CHECK((skipped() == 1 && skipped() == 0));

    for (const ObjectHandle actor : {mover, judge}) {
        AttachActor(bed.world, actor, RootOf(bed.world, actor == mover ? other : lead));
        CHECK(skipped() == 0);
        MoveActor(bed.world, actor, Vec3d(20.0, 0.0, 0.0));
        CHECK(skipped() == 1); // 붙은 채로 움직였다
        DetachActor(bed.world, actor);
        CHECK(skipped() == 0);
        MoveActor(bed.world, actor, Vec3d(30.0, 0.0, 0.0));
        CHECK(skipped() == 1);
    }

    CHECK((bed.IsWith(mover, mover) && bed.IsWith(other, other)));

    // 붙은 것은 한 단계씩 쓴다. 그 길이 속도 때문에 다시 적는 것도 묶음은 그대로다.
    AttachActor(bed.world, mover, RootOf(bed.world, other));
    CHECK(skipped() == 0);
    accelerate(mover);
    CHECK((skipped() == 1 && skipped() == 1 && skipped() == 1));
}

// 게임이 재정의한 Velocity는 무엇이든 바꿀 수 있다. 함께 빌린 주소가 옛것이 되어도 그것에 쓰거나 그
// 값을 읽지 않는다.
TEST(NetPlacementAtOnce_VelocityMayChangeWhatWasBorrowed) {
    RangeBed bed;
    const ObjectHandle first = bed.Spawn(0.0);
    const ObjectHandle second = bed.Spawn(100.0);
    bed.Pass(2);
    struct Change {
        RangeBed& bed;
        ObjectHandle first;
        ObjectHandle second;
        bool registersAgain = false;
        uint32 calls = 0;
    } change{.bed = bed, .first = first, .second = second};
    const auto onVelocity = [](const PlacedActor& actor, void* user) noexcept {
        auto& change = *static_cast<Change*>(user);
        if (actor.Handle() != change.first || change.calls++ != 0) {
            return;
        }

        World& world = change.bed.world;
        if (change.registersAgain) {
            // 뒤에 쓸 것이 다른 번호와 다른 NetTransform을 얻는다.
            CHECK((change.bed.server.SetReplicated(change.second, false) &&
                   change.bed.server.SetReplicated(change.second, true)));
            return;
        }

        // 자기 루트를 바꾼다. 앞의 루트는 부모 없이 남는다.
        auto root = world.AddComponent<SceneComponent>(change.first);
        REQUIRE(root);
        CHECK(world.With<Actor>(change.first, [&](Actor& self) noexcept {
            return self.SetRootComponent(root.Value());
        }));
        MoveActor(world, change.first, Vec3d(77.0, 0.0, 0.0));
    };
    PlacedActor::SetVelocityHook(onVelocity, &change);
    MoveActor(bed.world, first, Vec3d(10.0, 0.0, 0.0));
    bed.Pass(2);
    CHECK((change.calls != 0 && ValuesOf(bed.server, first).placement.location.x == 77.0));

    change.registersAgain = true;
    change.calls = 0;
    const NetObjectId before = bed.server.Find(second);
    MoveActor(bed.world, first, Vec3d(20.0, 0.0, 0.0));
    MoveActor(bed.world, second, Vec3d(110.0, 0.0, 0.0));
    NetPlacementWriter& placements = bed.server.replication->Placements();
    const uint64 atOnce = placements.WrittenAtOnce();
    REQUIRE(placements.Take());
    placements.Update();
    CHECK((change.calls != 0 && bed.server.Find(second) != before));
    CHECK(placements.WrittenAtOnce() == atOnce); // 바꾼 것도 그 뒤의 것도 한 단계씩 쓴다
    CHECK(ValuesOf(bed.server, second).placement.location.x == 110.0);
    bed.Pass(2);
    CHECK(ValuesOf(bed.server, second).placement.location.x == 110.0);
    PlacedActor::SetVelocityHook(nullptr, nullptr);
}

// 한 번에 빌리는 수보다 많이 움직여도 저마다의 자리가 나간다. 그 길로 쓸 수 없는 것과 없어지는 것이
// 섞여 있다.
TEST(NetPlacementAtOnce_LongPassesWriteEveryActor) {
    constexpr uint32 Count = 150;
    RangeBed bed;
    Array<ObjectHandle> actors(bed.server.allocator);
    const ObjectHandle hub = bed.Spawn(0.0);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(actors.TryPushBack(bed.Spawn(index)));
    }

    bed.Pass(2);
    const auto isRider = [](uint32 index) noexcept { return index % 9 == 4 || index == 63; };
    const auto isGone = [](uint32 index) noexcept { return index % 11 == 5 || index == 64; };
    uint32 plain = 0;
    for (uint32 index = 0; index < Count; ++index) {
        if (isGone(index)) {
            continue;
        }

        if (isRider(index)) {
            AttachActor(bed.world, actors[index], RootOf(bed.world, hub));
        } else {
            ++plain;
        }

        MoveActor(bed.world, actors[index], Vec3d(index, 5.0, 0.0));
    }

    for (uint32 index = 0; index < Count; ++index) {
        if (isGone(index)) {
            MoveActor(bed.world, actors[index], Vec3d(index, 5.0, 0.0));
            CHECK(bed.world.DestroyActor(actors[index]));
        }
    }

    const uint64 before = bed.server.replication->Placements().WrittenAtOnce();
    bed.Pass();
    CHECK(bed.server.replication->Placements().WrittenAtOnce() - before == plain);
    for (uint32 index = 0; index < Count; ++index) {
        if (isGone(index)) {
            CHECK(bed.server.Find(actors[index]).IsNull());
            continue;
        }

        const NetPlacement placement = ValuesOf(bed.server, actors[index]).placement;
        CHECK(placement.location == Vec3d(index, 5.0, 0.0));
        CHECK((placement.mode ==
               (isRider(index) ? NetPlacementMode::Attached : NetPlacementMode::World)));
    }
}

// 붙은 곳이 그대로인 component는 자리만 쓴다. 다시 붙거나, 순간이동하거나, 따르는지·보임이
// 바뀌거나, 부모가 없거나, 셀 수 없는 자리면 붙은 곳부터 다시 정한다.
TEST(NetPlacementAtOnce_PartsWriteOnlyTheirPlace) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle actor = bed.Spawn(0.0);
    const ObjectHandle other = bed.Spawn(100.0);
    // 거리로 거르는 것끼리는 함께 보인다고 할 수 없어 붙은 채로 보내지 않는다.
    CHECK(bed.server.SetFilter(other, NetFilterKind::Always));
    const ObjectHandle arm = ArmOf(world, actor);
    const NetComponentWriter& parts = bed.server.replication->Components();
    FlagComponent(world, arm);
    bed.Pass(2);
    uint64 seen = parts.WrittenAtOnce();
    const auto wrote = [&]() noexcept {
        bed.Pass();
        const uint64 since = parts.WrittenAtOnce() - seen;
        seen = parts.WrittenAtOnce();
        return since;
    };
    const auto change = [&](auto&& fn) noexcept { CHECK(world.With<SceneComponent>(arm, fn)); };
    const auto placement = [&]() noexcept { return PartValuesOf(bed.server, arm).placement; };
    CHECK(wrote() == 0);
    double x = 10.0;
    const auto move = [&]() noexcept {
        x += 10.0;
        MoveComponent(world, arm, Vec3d(x, 1.0, 2.0));
    };
    const auto isPlain = [&]() noexcept {
        move();
        const NetPlacement before = placement();
        const bool atOnce = wrote() == 1;
        NetPlacement expected = before;
        expected.location = Vec3d(x, 1.0, 2.0);
        return atOnce && placement() == expected;
    };
    CHECK(isPlain());
    // 돌리고 키운 것도 자리다.
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    change([&](SceneComponent& scene) noexcept { return scene.SetRelativeRotation(turned); });
    change([](SceneComponent& scene) noexcept {
        return scene.SetRelativeScale(Vec3d(2.0, 1.0, 1.0));
    });
    CHECK(wrote() == 1);
    CHECK((AngularDistance(placement().rotation, turned) < 1.0e-6 &&
           placement().scale == Vec3d(2.0, 1.0, 1.0)));

    change([](SceneComponent& scene) noexcept { return scene.SetAbsolute(false, true, false); });
    CHECK((wrote() == 0 && placement().absolute == NetPlacement::AbsoluteRotation));
    CHECK(isPlain());

    const uint8 teleports = placement().teleports;
    world.MarkComponentMoved(MovedComponent{.component = arm, .teleported = true});
    CHECK((wrote() == 0 && placement().teleports == NetPlacement::NextCount(teleports)));
    CHECK(isPlain());

    // 움직이기도 한 것이다. 움직인 것만 보면 앞의 부모를 가리킨 채 남는다.
    for (const ObjectHandle parent : {MountOf(world, other), RootOf(world, actor)}) {
        AttachComponent(world, arm, parent, "Grip");
        move();
        CHECK(wrote() == 0);
        CHECK((placement().parent.Handle() == world.GetOwningActor(parent) &&
               placement().location.x == x));
        CHECK(isPlain());
    }

    change([](SceneComponent& scene) noexcept { scene.SetHiddenInGame(true); });
    move();
    CHECK((wrote() == 0 && PartValuesOf(bed.server, arm).shown.hiddenInGame));
    CHECK(isPlain());

    for (const bool follows : {false, true}) {
        change([follows](SceneComponent& scene) noexcept {
            return scene.SetReplicateTransform(follows);
        });
        move();
        CHECK((wrote() == 0 && placement().Follows() == follows && placement().location.x == x));
        CHECK(isPlain());
    }

    DetachComponent(world, arm);
    CHECK((wrote() == 0 && placement().mode == NetPlacementMode::World));
    move();
    CHECK((wrote() == 0 && placement().location.x == x));
    AttachComponent(world, arm, RootOf(world, actor));
    CHECK(wrote() == 0);
    CHECK(isPlain());

    // 셀 수 없는 자리는 한 번 알리고 앞의 자리를 둔다.
    const NetPlacement last = placement();
    CHECK(bed.logs.errors == 0);
    auto type = world.Objects().AcquireType(world.Access(), arm);
    PropertyPathBuffer path;
    REQUIRE((type && ParsePropertyPath(type.Value(), "relativeTransform.translation.x", path)));
    FieldValue value(bed.server.allocator);
    value.kind = ValueKind::Float64;
    value.float64 = platform::PlatformMath::QuietNaN<double>();
    REQUIRE(PathWrite(world.Objects(), world.Access(), arm, path.View(), value));
    CHECK((wrote() == 0 && placement().location.IsFinite() && bed.logs.errors == 1));
    CHECK(placement().rotation == last.rotation);
    bed.logs.errors = 0;
    CHECK(isPlain());
}

// 앞서 쓴 Actor의 속도를 묻다가 게임이 다른 Actor의 받는 연결을 바꿀 수 있다. World에는 적히지
// 않는다. 거기에 붙은 component는 그 패스에 다시 찾는다.
TEST(NetPlacementAtOnce_PartsNoticeNewAudiences) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle hub = bed.Spawn(0.0);
    const ObjectHandle rider = bed.Spawn(0.0);
    const ObjectHandle mover = bed.Spawn(0.0);
    const ObjectHandle arm = ArmOf(world, rider);
    CHECK(bed.server.SetFilter(hub, NetFilterKind::Always));
    FlagComponent(world, arm);
    AttachComponent(world, arm, RootOf(world, hub));
    bed.Pass(2);
    const auto mode = [&]() noexcept { return PartValuesOf(bed.server, arm).placement.mode; };
    REQUIRE(mode() == NetPlacementMode::Attached);
    struct Change {
        RangeBed& bed;
        ObjectHandle hub;
        ObjectHandle mover;
        NetObjectFilter filter = NetObjectFilter::OwnerOnly;
        bool isDone = false;
    } change{.bed = bed, .hub = hub, .mover = mover};
    PlacedActor::SetVelocityHook(
        [](const PlacedActor& actor, void* user) noexcept {
            auto& change = *static_cast<Change*>(user);
            if (actor.Handle() == change.mover && !change.isDone) {
                change.isDone = true;
                CHECK(change.bed.server.Server().SetFilter(change.bed.server.Find(change.hub),
                                                           change.filter, true));
            }
        },
        &change);
    for (uint32 round = 1; round <= 2; ++round) {
        change.isDone = false;
        MoveActor(world, mover, Vec3d(10.0 * round, 0.0, 0.0));
        MoveComponent(world, arm, Vec3d(20.0 * round, 0.0, 0.0));
        bed.Pass();
        CHECK(change.isDone);
        // 모두에게 가는 것에는 붙은 채로 있을 수 있다.
        CHECK(mode() == (round == 1 ? NetPlacementMode::World : NetPlacementMode::Attached));
        change.filter = NetObjectFilter::Always;
    }

    PlacedActor::SetVelocityHook(nullptr, nullptr);
}

// 받는 연결을 끝까지 맞추지 못한 패스에는 모두 붙은 곳부터 다시 정한다. 트럭의 필터 이름을 적을
// 메모리가 없으면 딸린 것이 따르지 못한다. 맞추고 나면 다시 자리만 쓴다.
TEST(NetPlacementAtOnce_PartsWaitForFollowedAudiences) {
    constexpr CrewMember Members[] = {{.replicated = true}, {.parent = 0}, {.replicated = true}};
    CrewLink link;
    link.Open(Members);
    REQUIRE((link.IsCompanion(1) && !link.IsCompanion(2)));
    World& world = link.Server();
    const ObjectHandle arm = ArmOf(world, link.There(2));
    const NetComponentWriter& parts = link.server.replication->Components();
    FlagComponent(world, arm);
    link.Settle();
    double x = 0.0;
    // Prepare는 부르지 않는다. 적지 못한 이름을 다시 적으면서 component도 모두 다시 정하게 하므로,
    // 부르면 받는 연결과 상관없이 하나씩 쓴다.
    const auto wrote = [&]() noexcept {
        x += 10.0;
        const uint64 before = parts.WrittenAtOnce();
        MoveComponent(world, arm, Vec3d(x, 0.0, 0.0));
        link.server.Frame();
        ++link.server.tick;
        link.server.replication->Capture(
            link.server.tick, {.nowMs = uint64{link.server.tick} * 100, .tickMs = 100.0});
        const NetPlacement placement = PartValuesOf(link.server, arm).placement;
        CHECK(placement.mode == NetPlacementMode::Attached);
        CHECK(placement.location == Vec3d(x, 0.0, 0.0));
        return parts.WrittenAtOnce() - before;
    };
    CHECK(wrote() == 1);
    link.server.failing.FailFromAttempt(1);
    (void)link.server.SetFilter(link.There(0), NetFilterKind::Custom);
    link.server.failing.DisableFailure();
    CHECK(wrote() == 0);
    link.Settle();
    CHECK(wrote() == 1);
}

// 부모의 GetSocketTransform에서 게임이 뒤 차례의 것을 바꾼다. 앞의 것을 쓰는 동안 불린다. 뒤의 것은
// 바뀐 대로 나간다. 하나씩 읽을 때와 같다.
TEST(NetPlacementAtOnce_PartsNoticeSocketsThatChangeThem) {
    enum class Act : uint8 {
        Move,
        Attach,
        Hide,
        Filter,
        Stop,
        Restart,
        Destroy
    };
    for (const bool atOnce : {true, false}) {
        for (const Act act : {Act::Move, Act::Attach, Act::Hide, Act::Filter, Act::Stop,
                              Act::Restart, Act::Destroy}) {
            RangeBed bed;
            bed.server.replication->SetReadsAtOnce(atOnce);
            World& world = bed.world;
            const ObjectHandle hubs[] = {bed.Spawn(0.0), bed.Spawn(0.0), bed.Spawn(0.0)};
            for (const ObjectHandle hub : hubs) {
                CHECK(bed.server.SetFilter(hub, NetFilterKind::Always));
            }

            const ObjectHandle first = ArmOf(world, bed.Spawn(0.0));
            const ObjectHandle later = ArmOf(world, bed.Spawn(0.0));
            FlagComponent(world, first);
            FlagComponent(world, later);
            AttachComponent(world, later, RootOf(world, hubs[1]));
            bed.Pass(2);
            const NetComponentWriter& parts = bed.server.replication->Components();
            REQUIRE(PartValuesOf(bed.server, later).placement.parent.Handle() == hubs[1]);
            struct Change {
                RangeBed& bed;
                const ObjectHandle (&hubs)[3];
                ObjectHandle later;
                Act act;
                uint32 count = 0;
            } change{.bed = bed, .hubs = hubs, .later = later, .act = act};
            // 붙는 동안에도 부르므로 붙인 뒤에 건다. 붙은 것이 움직였으니 쓸 때 다시 묻는다.
            AttachComponent(world, first, MountOf(world, hubs[0]), "Grip");
            MoveComponent(world, first, Vec3d(1.0, 0.0, 0.0));
            MoveComponent(world, later, Vec3d(20.0, 0.0, 0.0));
            PlacedArm::SetSocketHook(
                [](const PlacedArm&, void* user) noexcept {
                    auto& change = *static_cast<Change*>(user);
                    if (++change.count != 1) {
                        return;
                    }

                    World& world = change.bed.world;
                    NetServerReplication& server = change.bed.server.Server();
                    switch (change.act) {
                    case Act::Move:
                        MoveComponent(world, change.later, Vec3d(30.0, 0.0, 0.0));
                        break;
                    case Act::Attach:
                        AttachComponent(world, change.later, RootOf(world, change.hubs[2]));
                        break;
                    case Act::Hide:
                        CHECK(world.With<SceneComponent>(
                            change.later,
                            [](SceneComponent& scene) noexcept { scene.SetHiddenInGame(true); }));
                        break;
                    case Act::Filter:
                        CHECK(server.SetFilter(server.Find(change.hubs[1]),
                                               NetObjectFilter::OwnerOnly, true));
                        break;
                    case Act::Stop:
                        FlagComponent(world, change.later, false);
                        break;
                    case Act::Restart:
                        FlagComponent(world, change.later, false);
                        FlagComponent(world, change.later, true);
                        break;
                    case Act::Destroy:
                        CHECK(world.DestroyComponent(change.later));
                        break;
                    }
                },
                &change);
            const uint64 before = parts.WrittenAtOnce();
            bed.Pass();
            PlacedArm::SetSocketHook(nullptr, nullptr);
            REQUIRE(change.count != 0);
            CHECK(parts.WrittenAtOnce() == before);
            const PartValues values = PartValuesOf(bed.server, later);
            switch (act) {
            case Act::Move:
                CHECK(values.placement.location == Vec3d(30.0, 0.0, 0.0));
                break;
            case Act::Attach:
                CHECK(values.placement.parent.Handle() == hubs[2]);
                break;
            case Act::Hide:
                CHECK(values.shown.hiddenInGame);
                break;
            case Act::Filter:
                CHECK(values.placement.mode == NetPlacementMode::World);
                break;
            case Act::Stop:
                CHECK(!values.isShared);
                CHECK(world.With<SceneComponent>(later, [](SceneComponent& scene) noexcept {
                    CHECK(scene.TransformTracking() == ComponentTransformTracking::None);
                }));
                break;
            case Act::Restart:
                CHECK((values.isShared && values.placement.location == Vec3d(20.0, 0.0, 0.0)));
                CHECK(values.placement.parent.Handle() == hubs[1]);
                break;
            case Act::Destroy:
                break;
            }

            // 뒤 패스도 여느 때와 같다.
            bed.Pass(2);
            CHECK((act != Act::Destroy || !PartValuesOf(bed.server, later).isShared));
            CHECK(bed.logs.errors == 0);
        }
    }
}

// 한 번에 빌리는 수보다 많은 component가 움직여도 저마다의 자리가 나간다. 다시 붙은 것과 없어지는
// 것이 섞여 있다.
TEST(NetPlacementAtOnce_LongPassesWriteEveryPart) {
    constexpr uint32 Count = 150;
    RangeBed bed;
    World& world = bed.world;
    Array<ObjectHandle> actors(bed.server.allocator);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(actors.TryPushBack(bed.Spawn(index)));
        FlagComponent(world, ArmOf(world, actors[index]));
    }

    bed.Pass(2);
    const auto isMoved = [](uint32 index) noexcept { return index % 9 == 4 || index == 63; };
    const auto isGone = [](uint32 index) noexcept { return index % 11 == 5 || index == 64; };
    uint32 plain = 0;
    for (uint32 index = 0; index < Count; ++index) {
        const ObjectHandle arm = ArmOf(world, actors[index]);
        if (isMoved(index)) {
            AttachComponent(world, arm, MountOf(world, actors[index]));
        }

        MoveComponent(world, arm, Vec3d(index, 5.0, 0.0));
        if (isGone(index)) {
            CHECK(world.DestroyActor(actors[index]));
        } else {
            plain += isMoved(index) ? 0 : 1;
        }
    }

    const NetComponentWriter& parts = bed.server.replication->Components();
    const uint64 before = parts.WrittenAtOnce();
    bed.Pass();
    CHECK(parts.WrittenAtOnce() - before == plain);
    for (uint32 index = 0; index < Count; ++index) {
        if (isGone(index)) {
            continue;
        }

        const NetPlacement placement =
            PartValuesOf(bed.server, ArmOf(world, actors[index])).placement;
        CHECK((placement.location == Vec3d(index, 5.0, 0.0) &&
               placement.target ==
                   (isMoved(index) ? NetPlacementTarget::Part : NetPlacementTarget::Declared)));
    }
}

// 멈춘 뒤의 0이 나간다. 속도만 바뀐 것도 이동으로 적힌다.
TEST(NetPlacementAtOnce_StoppingSendsZero) {
    RangeBed bed;
    const ObjectHandle mover = bed.Spawn(0.0);
    bed.Pass(2);
    const auto setVelocity = [&](const Vec3d& velocity) noexcept {
        CHECK(bed.world.With<SceneComponent>(
            RootOf(bed.world, mover),
            [&](SceneComponent& scene) noexcept { scene.SetComponentVelocity(velocity); }));
    };
    const uint64 before = bed.server.replication->Placements().WrittenAtOnce();
    setVelocity(Vec3d(5.0, 0.0, 0.0));
    bed.Pass();
    CHECK(ValuesOf(bed.server, mover).velocity == Vec3d(5.0, 0.0, 0.0));
    bed.Pass(3); // 0이 아닌 동안 패스마다 다시 읽는다
    CHECK(bed.server.replication->Placements().WrittenAtOnce() - before == 4);
    setVelocity(Vec3d());
    bed.Pass();
    CHECK(ValuesOf(bed.server, mover).velocity == Vec3d());
}

} // namespace rocks::net::test::net_placement_at_once_tests_file
