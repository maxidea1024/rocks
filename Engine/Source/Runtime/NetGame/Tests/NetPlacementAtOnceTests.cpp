#include "NetInterestTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <stdio.h>

// 붙지 않은 Actor의 이동은 한 번에 읽고 쓴다(Docs/Design/GameNetworking 7.34절). 한 단계씩 읽는
// 길과 언제나 같은 값, 같은 자리, 같은 byte여야 한다.
namespace rocks::net::test::net_placement_at_once_tests_file {

namespace {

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

// 같은 일을 겪는 World 둘 가운데 하나다. 네트워킹의 할당기는 스레드에 하나이므로, 일할 때마다 이쪽
// 것으로 바꾼다. 아니면 나중에 만든 쪽의 메모리를 쓴다.
struct Side {
    explicit Side(bool atOnce) noexcept : actors(bed.server.allocator) {
        bed.server.replication->Placements().SetReadsAtOnce(atOnce);
        for (uint32 index = 0; index < ActorCount; ++index) {
            // 차례로 거리로 거르는 것, 필터에 이름이 없어 아무에게도 안 가는 것, 모두에게 가는
            // 것이다.
            const ObjectHandle actor = bed.Spawn(200.0 * index, false);
            bed.SetRange(actor, static_cast<float>(Range));
            REQUIRE(bed.server.SetFilter(actor, index % 3 == 0   ? NetFilterKind::Always
                                                : index % 5 == 4 ? NetFilterKind::Custom
                                                                 : NetFilterKind::Spatial));
            REQUIRE(bed.server.SetReplicated(actor, true));
            REQUIRE(actors.TryPushBack(actor));
        }
    }

    World& Of() noexcept {
        return bed.world;
    }

    uint64 WrittenAtOnce() noexcept {
        return bed.server.replication->Placements().WrittenAtOnce();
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
    step.kind = pick(24);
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

bool IsSame(Side& left, Side& right, uint32 number) noexcept {
    Values one = ValuesOf(left.bed.server, left.actors[number]);
    Values two = ValuesOf(right.bed.server, right.actors[number]);
    const Owner first = TakeOwner(left, one.placement);
    const Owner second = TakeOwner(right, two.placement);
    const uint32 index = left.bed.server.Find(left.actors[number]).Index();
    NetInterest& stepped = left.bed.Interest();
    NetInterest& atOnce = right.bed.Interest();
    const bool isPlaced = stepped.HasPlace(index);
    return right.bed.server.Find(right.actors[number]).Index() == index && first == second &&
           one.placement == two.placement && one.velocity == two.velocity &&
           isPlaced == atOnce.HasPlace(index) && stepped.RootOf(index) == atOnce.RootOf(index) &&
           (!isPlaced || stepped.PlaceOf(index) == atOnce.PlaceOf(index));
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

} // namespace

TEST(NetPlacementAtOnce_WritesWhatTheStepsWrite) {
    uint64 atOnce = 0;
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
        CHECK(slow.WrittenAtOnce() == 0);
        atOnce += fast.WrittenAtOnce();
    }

    // 빠른 길을 정말 지났다.
    CHECK((atOnce > 1'000 && bytes > 10'000));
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
