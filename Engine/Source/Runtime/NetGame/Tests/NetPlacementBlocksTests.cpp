#include "NetInterestTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetGame/NetTransform.generated.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 움직인 Actor의 자리를 세 걸음으로 쓴다: 빌리고, worker가 읽고, 꺼낸 순서로 쓴다(Docs/Design/
// GameNetworking 7.48절). 누가 어떤 순서로 읽어도, 쓰는 동안 게임이 무엇을 바꿔도 한 단계씩 쓴 것과
// 같다.
namespace rocks::net::test::net_placement_blocks_tests_file {

namespace {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;

struct Written {
    NetPlacement placement;
    Vec3d velocity;
    bool isShared = false;
};

Written WrittenOf(ServerWorld& server, ObjectHandle actor) noexcept {
    const ObjectHandle transform =
        server.replication->Placements().TransformOf(server.Server().Find(actor));
    if (transform.IsNull()) {
        return {};
    }

    auto read = server.world->With<NetTransform>(transform, [](NetTransform& value) noexcept {
        return Written{
            .placement = value.Placement(), .velocity = value.Velocity(), .isShared = true};
    });
    CHECK(read);
    return read ? read.Value() : Written{};
}

// 서로 다른 World의 것도 견주므로 가리키는 것은 자리로 본다.
bool IsSame(const Written& left, const Written& right) noexcept {
    const NetPlacement& a = left.placement;
    const NetPlacement& b = right.placement;
    return left.isShared == right.isShared && left.velocity == right.velocity && a.mode == b.mode &&
           a.target == b.target && a.parent.Handle().slot == b.parent.Handle().slot &&
           a.part.Handle().slot == b.part.Handle().slot && a.declared == b.declared &&
           a.socket == b.socket && a.location == b.location && a.rotation == b.rotation &&
           a.scale == b.scale && a.absolute == b.absolute && a.welded == b.welded &&
           a.follows == b.follows && a.teleports == b.teleports;
}

void SetSpeed(World& world, ObjectHandle actor, const Vec3d& velocity) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(velocity);
    }));
}

uint64 AtOnce(RangeBed& bed) noexcept {
    return bed.server.replication->Placements().WrittenAtOnce();
}

ObjectHandle SpawnHub(RangeBed& bed) noexcept {
    const ObjectHandle hub = bed.Spawn(0.0);
    CHECK(bed.server.SetFilter(hub, NetFilterKind::Always));
    return hub;
}

// 네트워킹의 할당기는 스레드에 하나라, World 둘을 함께 쓰면 일할 때마다 이쪽 것으로 바꾼다.
//
// 한 번에 빌리는 수보다 많은 Actor다. 붙은 것과 떨어진 것, 속도가 있는 것이 섞여 있다.
struct Crowd {
    static constexpr uint32 Count = 150;

    // hasBlocks가 거짓이면 빌릴 자리를 아직 잡지 않은 채로 둔다.
    explicit Crowd(bool hasBlocks = true) noexcept : actors(bed.server.allocator) {
        bed.server.replication->SetReadsAtOnce(hasBlocks);
        const ObjectHandle hub = SpawnHub(bed);
        for (uint32 index = 0; index < Count; ++index) {
            const ObjectHandle actor = bed.Spawn(index);
            REQUIRE(actors.TryPushBack(actor));
            if (index % 3 == 1) {
                AttachActor(bed.world, actor, RootOf(bed.world, hub));
            }
        }

        bed.Pass(2);
        bed.server.replication->SetReadsAtOnce(true);
    }

    // 모두 옮기고 돌린다.
    void Move(double step) noexcept {
        const ScopedNetAllocatorOverride memory(bed.server.failing);
        for (uint32 index = 0; index < Count; ++index) {
            Transform next;
            next.translation = Vec3d(index + step * 0.1, 1.0 / (index + 3.0), step);
            next.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), step / (index + 7.0));
            next.scale = Vec3d(1.0, 1.0 + index / 7.0, 0.3);
            CHECK(bed.world.With<SceneComponent>(
                RootOf(bed.world, actors[index]), [&](SceneComponent& scene) noexcept {
                    CHECK(scene.SetRelativeTransform(next));
                    scene.SetComponentVelocity(Vec3d(index % 4 == 0 ? step / 3.0 : 0.0, 0.0, 0.0));
                }));
        }
    }

    // 꺼내 쓴 것 가운데 빠른 길로 간 수다.
    uint64 Write(NetJobRunner* runner = nullptr) noexcept {
        const ScopedNetAllocatorOverride memory(bed.server.failing);
        NetPlacementWriter& placements = bed.server.replication->Placements();
        const uint64 before = placements.WrittenAtOnce();
        CHECK(placements.Take());
        (void)placements.Update(runner);
        return placements.WrittenAtOnce() - before;
    }

    RangeBed bed;
    Array<ObjectHandle> actors;
};

bool IsSame(Crowd& left, Crowd& right) noexcept {
    for (uint32 index = 0; index < Crowd::Count; ++index) {
        if (!IsSame(WrittenOf(left.bed.server, left.actors[index]),
                    WrittenOf(right.bed.server, right.actors[index]))) {
            printf("  actor %u differs\n", index);
            return false;
        }
    }

    return true;
}

} // namespace

// 누가 어떤 순서로 읽어도, 게임 스레드의 부동소수점 환경이 무엇이어도 같은 값이다.
TEST(NetPlacementBlocks_EveryWayWritesTheSame) {
    NetJobWorkers workers(4);
    NetJobRunner runners[5];
    runners[0].SetSerial();
    runners[1].SetShuffled(7, 3);
    runners[2].SetShuffled(8, 5);
    runners[3].SetElsewhere();
    runners[4].SetWorkers(&workers.scheduler);
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    for (NetJobRunner& runner : runners) {
        Crowd expected;
        Crowd crowd;
        for (uint32 step = 1; step <= 3; ++step) {
            expected.Move(step);
            crowd.Move(step);
            CHECK(expected.Write() == Crowd::Count);
            platform::detail::WriteFloatingPointControl(usual |
                                                        platform::detail::RoundTowardZeroBits());
            const uint64 written = crowd.Write(&runner);
            platform::detail::WriteFloatingPointControl(usual);
            CHECK(written == Crowd::Count);
            CHECK(runner.LastTimes().workers != 0);
            CHECK(IsSame(crowd, expected));
        }
    }

    runners[4].SetWorkers(nullptr);
}

// 한 단계씩 쓴 것과 같다. 한 번에 빌리는 묶음의 수가 얼마여도 그렇다.
TEST(NetPlacementBlocks_EveryLimitWritesWhatTheStepsWrite) {
    for (const uint32 blocks : {1u, 2u, 32u}) {
        Crowd slow;
        Crowd fast;
        slow.bed.server.replication->SetReadsAtOnce(false);
        fast.bed.server.replication->Placements().LimitBlocks(blocks);
        for (uint32 step = 1; step <= 3; ++step) {
            slow.Move(step);
            fast.Move(step);
            CHECK(slow.Write() == 0);
            CHECK(fast.Write() == Crowd::Count);
            CHECK(IsSame(fast, slow));
        }
    }
}

// 붙은 채 움직이면 자리만 쓴다. 부모만 움직이면 쓸 것이 없고, 다시 정할 일이 있으면 한 단계씩 쓴다.
TEST(NetPlacementBlocks_AttachedActorsWriteOnlyTheirPlace) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle hub = SpawnHub(bed);
    const ObjectHandle rider = bed.Spawn(0.0);
    AttachActor(world, rider, RootOf(world, hub));
    bed.Pass(2);
    uint64 seen = AtOnce(bed);
    const auto wrote = [&]() noexcept {
        bed.Pass();
        const uint64 since = AtOnce(bed) - seen;
        seen += since;
        return since;
    };
    const auto root = [&](auto&& body) noexcept {
        CHECK(world.With<SceneComponent>(RootOf(world, rider), body));
    };
    CHECK(wrote() == 0);
    MoveActor(world, rider, Vec3d(5.0, 0.0, 0.0));
    CHECK(wrote() == 1);
    Written now = WrittenOf(bed.server, rider);
    CHECK((now.placement.mode == NetPlacementMode::Attached &&
           now.placement.location == Vec3d(5.0, 0.0, 0.0) && now.placement.parent.Handle() == hub));

    // 부모와 부모만 움직인 것이다. 범위는 월드 자리로 재므로 함께 간다.
    bed.LookFrom(bed.here, 0.0);
    MoveActor(world, hub, Vec3d(50.0 * Range, 0.0, 0.0));
    CHECK(wrote() == 2);
    CHECK(IsSame(WrittenOf(bed.server, rider), now));
    bed.Pass(100); // 범위에서 나가는 것은 조금 기다린다
    CHECK((!bed.Here(rider) && wrote() == 0));
    MoveActor(world, hub, Vec3d());
    CHECK((wrote() == 2 && bed.Here(rider)));

    // 속도는 0이 될 때까지 다시 읽는다.
    SetSpeed(world, rider, Vec3d(3.0, 0.0, 0.0));
    CHECK((wrote() == 1 && WrittenOf(bed.server, rider).velocity == Vec3d(3.0, 0.0, 0.0)));
    CHECK(wrote() == 1);
    SetSpeed(world, rider, Vec3d());
    CHECK((wrote() == 1 && WrittenOf(bed.server, rider).velocity == Vec3d()));
    CHECK(wrote() == 0);

    // 절대 플래그, 순간이동, 따르는지, 유한하지 않은 자리는 한 단계씩 쓴다.
    root([](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(true, false, false)); });
    CHECK((wrote() == 0 &&
           WrittenOf(bed.server, rider).placement.absolute == NetPlacement::AbsoluteLocation));
    MoveActor(world, rider, Vec3d(6.0, 0.0, 0.0));
    CHECK((wrote() == 1 &&
           WrittenOf(bed.server, rider).placement.absolute == NetPlacement::AbsoluteLocation));
    root([](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(false, false, false)); });
    CHECK(wrote() == 0);
    now = WrittenOf(bed.server, rider);
    TeleportActor(world, rider, Vec3d(7.0, 0.0, 0.0));
    CHECK((wrote() == 0 && WrittenOf(bed.server, rider).placement.teleports ==
                               NetPlacement::NextCount(now.placement.teleports)));
    for (const bool follows : {false, true}) {
        CHECK(world.With<Actor>(rider, [follows](Actor& value) noexcept {
            return value.SetReplicateTransform(follows);
        }));
        MoveActor(world, rider, Vec3d(7.5, 0.0, 0.0));
        CHECK((wrote() == 0 && WrittenOf(bed.server, rider).placement.Follows() == follows));
        MoveActor(world, rider, Vec3d(7.0, 0.0, 0.0));
        // 따르지 않으면 붙은 채로도 월드 자리를 쓴다.
        CHECK((wrote() == (follows ? 1 : 0) &&
               WrittenOf(bed.server, rider).placement.location == Vec3d(7.0, 0.0, 0.0)));
    }

    DetachActor(world, rider);
    CHECK(wrote() == 0);
    MoveActor(world, rider, Vec3d(8.0, 0.0, 0.0));
    CHECK((wrote() == 1 && WrittenOf(bed.server, rider).placement.mode == NetPlacementMode::World));
    CHECK(bed.logs.errors == 0);
}

// 셀 수 없는 자리와 속도는 한 단계씩 쓴다. 한 번 알리고, 받는 쪽은 앞의 자리를 둔다.
TEST(NetPlacementBlocks_BrokenValuesGoStepByStep) {
    const double broken = platform::PlatformMath::QuietNaN<double>();
    for (const bool isAttached : {false, true}) {
        for (const bool isPlace : {false, true}) {
            RangeBed bed;
            World& world = bed.world;
            const ObjectHandle hub = SpawnHub(bed);
            const ObjectHandle actor = bed.Spawn(0.0);
            if (isAttached) {
                AttachActor(world, actor, RootOf(world, hub));
            }

            bed.Pass(2);
            MoveActor(world, actor, Vec3d(5.0, 0.0, 0.0));
            bed.Pass();
            const uint64 before = AtOnce(bed);
            const Written last = WrittenOf(bed.server, actor);
            REQUIRE(bed.logs.errors == 0);
            if (isPlace) {
                const ObjectHandle root = RootOf(world, actor);
                auto type = world.Objects().AcquireType(world.Access(), root);
                PropertyPathBuffer path;
                REQUIRE((type &&
                         ParsePropertyPath(type.Value(), "relativeTransform.translation.x", path)));
                FieldValue value(bed.server.allocator);
                value.kind = ValueKind::Float64;
                value.float64 = broken;
                REQUIRE(PathWrite(world.Objects(), world.Access(), root, path.View(), value));
            } else {
                SetSpeed(world, actor, Vec3d(broken, 0.0, 0.0));
                MoveActor(world, actor, Vec3d(5.0, 0.0, 0.0));
            }

            bed.Pass();
            // 거리도 셀 수 없는 자리를 따로 한 번 알린다.
            CHECK((AtOnce(bed) == before && bed.logs.errors == (isPlace ? 2 : 1)));
            CHECK(IsSame(WrittenOf(bed.server, actor), last));
            bed.logs.errors = 0;
        }
    }
}

// 부모를 가리킬 수 없어 월드 자리로 보내던 것은 부모의 이동까지 적는다. 떼면 자기 것만 적게
// 되돌린다.
TEST(NetPlacementBlocks_DetachedActorsStopWatchingParents) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle hub = bed.Spawn(0.0, false);
    const ObjectHandle rider = bed.Spawn(0.0);
    const auto tracking = [&]() noexcept {
        auto read =
            world.With<SceneComponent>(RootOf(world, rider), [](SceneComponent& scene) noexcept {
                return scene.PlacementTracking();
            });
        CHECK(read);
        return read ? read.Value() : ActorTransformTracking::None;
    };
    AttachActor(world, rider, RootOf(world, hub));
    bed.Pass(2);
    REQUIRE(WrittenOf(bed.server, rider).placement.mode == NetPlacementMode::World);
    REQUIRE(tracking() == ActorTransformTracking::WithParent);
    uint64 before = AtOnce(bed);
    DetachActor(world, rider);
    bed.Pass();
    CHECK((AtOnce(bed) == before && tracking() == ActorTransformTracking::Own));
    before = AtOnce(bed);
    MoveActor(world, rider, Vec3d(5.0, 0.0, 0.0));
    bed.Pass();
    CHECK(AtOnce(bed) == before + 1);
}

// 딸린 것은 받는 쪽에 없는 것을 건너 붙은 곳을 찾는다. 바로 위의 것에 대한 자리로 쓰면 어긋난다.
TEST(NetPlacementBlocks_CompanionsGoStepByStep) {
    constexpr CrewMember Members[] = {
        {.replicated = true}, {.parent = 0, .createOnClients = false}, {.parent = 1}};
    CrewLink link;
    link.Open(Members);
    REQUIRE((link.IsCompanion(2) && !link.IsCompanion(1)));
    World& world = link.Server();
    const ObjectHandle companion = link.There(2);
    // 받는 쪽이 옮기는 것이라 이미 따르지 않는다고 적혀 있다. 스스로도 꺼 두면 그것으로는 가리지
    // 못한다.
    WriteReplicationFlag(world, companion, "replication.replicateTransform", false);
    link.Settle();
    const Vec3d last = WrittenOf(link.server, companion).placement.location;
    const NetPlacementWriter& placements = link.server.replication->Placements();
    const uint64 before = placements.WrittenAtOnce();
    MoveActor(world, companion, Vec3d(5.0, 0.0, 0.0));
    link.Settle(1);
    Written now = WrittenOf(link.server, companion);
    CHECK((now.placement.mode == NetPlacementMode::Attached && now.placement.location != last));
    MoveActor(world, companion, Vec3d(7.0, 0.0, 0.0));
    link.Settle(1);
    const Vec3d moved = WrittenOf(link.server, companion).placement.location;
    CHECK(moved == now.placement.location + Vec3d(2.0, 0.0, 0.0));
    CHECK(moved.x > 100.0); // 사이의 것의 자리가 들어 있다
    CHECK(placements.WrittenAtOnce() == before);
}

// 앵커가 있는 루트의 자리에는 World의 표가 든다. 한 단계씩 쓴다.
TEST(NetPlacementBlocks_AnchoredRootsGoStepByStep) {
    for (const bool isAttached : {false, true}) {
        RangeBed bed;
        World& world = bed.world;
        const ObjectHandle hub = SpawnHub(bed);
        const ObjectHandle actor = bed.Spawn(0.0);
        if (isAttached) {
            AttachActor(world, actor, RootOf(world, hub));
        }

        Transform anchor;
        anchor.translation = Vec3d(100.0, 0.0, 0.0);
        CHECK(world.SetComponentAnchor(RootOf(world, actor), anchor));
        bed.Pass(2);
        const uint64 before = AtOnce(bed);
        MoveActor(world, actor, Vec3d(5.0, 0.0, 0.0));
        bed.Pass();
        CHECK(AtOnce(bed) == before);
        CHECK(WrittenOf(bed.server, actor).placement.location == Vec3d(105.0, 0.0, 0.0));
    }
}

// 한 패스에 두 번 꺼낸 것은 앞의 것부터 차례로 쓴다. 다음 패스에는 다시 빠른 길로 간다.
TEST(NetPlacementBlocks_RepeatedActorsGoStepByStep) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle twice = bed.Spawn(0.0);
    const ObjectHandle once = bed.Spawn(0.0);
    bed.Pass(2);
    NetPlacementWriter& placements = bed.server.replication->Placements();
    const auto take = [&]() noexcept { REQUIRE(placements.Take()); };
    const auto wrote = [&]() noexcept {
        const uint64 before = AtOnce(bed);
        (void)placements.Update();
        return AtOnce(bed) - before;
    };
    for (uint32 round = 1; round <= 3; ++round) {
        const uint8 teleports = WrittenOf(bed.server, twice).placement.teleports;
        MoveActor(world, twice, Vec3d(round, 0.0, 0.0));
        MoveActor(world, once, Vec3d(round, 0.0, 0.0));
        take();
        TeleportActor(world, twice, Vec3d(round, 1.0, 0.0));
        take();
        CHECK(wrote() == 1);
        const NetPlacement placement = WrittenOf(bed.server, twice).placement;
        CHECK((placement.location == Vec3d(round, 1.0, 0.0) &&
               placement.teleports == NetPlacement::NextCount(teleports)));

        MoveActor(world, twice, Vec3d(round, 2.0, 0.0));
        MoveActor(world, once, Vec3d(round, 2.0, 0.0));
        take();
        MoveActor(world, twice, Vec3d(round, 3.0, 0.0));
        take();
        CHECK(wrote() == 1); // 순간이동이 아니어도 그렇다

        MoveActor(world, twice, Vec3d(round, 4.0, 0.0));
        MoveActor(world, once, Vec3d(round, 4.0, 0.0));
        take();
        CHECK(wrote() == 2);
        CHECK(WrittenOf(bed.server, twice).placement.location == Vec3d(round, 4.0, 0.0));
    }
}

// 꺼낸 뒤에 무엇이든 바뀌면 꺼낸 것의 표시를 믿지 않는다. 한 단계씩 써서 지금 값을 쓴다.
TEST(NetPlacementBlocks_ChangesAfterTheTakeAreSeen) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle hubs[] = {SpawnHub(bed), SpawnHub(bed)};
    const ObjectHandle rider = bed.Spawn(0.0);
    const ObjectHandle other = bed.Spawn(0.0);
    AttachActor(world, rider, RootOf(world, hubs[0]));
    bed.Pass(2);
    NetPlacementWriter& placements = bed.server.replication->Placements();
    const auto wrote = [&](auto&& change) noexcept {
        MoveActor(world, rider, Vec3d(LocationOf(world, rider).x + 1.0, 0.0, 0.0));
        CHECK(placements.Take());
        change();
        const uint64 before = AtOnce(bed);
        (void)placements.Update();
        return AtOnce(bed) - before;
    };
    CHECK(wrote([]() noexcept {}) == 1);
    CHECK(wrote([&]() noexcept { AttachActor(world, rider, RootOf(world, hubs[1])); }) == 0);
    CHECK(WrittenOf(bed.server, rider).placement.parent.Handle() == hubs[1]);
    bed.Pass(2);
    // 받는 연결만 바뀌면 World에는 적히지 않는다.
    NetServerReplication& server = bed.server.Server();
    CHECK(wrote([&]() noexcept {
              CHECK(server.SetFilter(server.Find(hubs[1]), NetObjectFilter::OwnerOnly, true));
          }) == 0);
    CHECK(WrittenOf(bed.server, rider).placement.mode == NetPlacementMode::World);
    bed.Pass(2);
    CHECK(wrote([&]() noexcept { CHECK(world.DestroyActor(other)); }) == 0);
}

// 빌릴 자리를 잡을 메모리가 모자라면 있는 만큼으로 쓰고, 하나도 없으면 한 단계씩 쓴다. 쓰는 값은
// 같다.
TEST(NetPlacementBlocks_MemoryFailuresWriteTheSame) {
    uint32 slowest = 0;
    uint32 partial = 0;
    bool isReached = true;
    for (uint64 attempt = 1; isReached; ++attempt) {
        Crowd expected;
        Crowd crowd(false);
        expected.Move(1.0);
        crowd.Move(1.0);
        CHECK(expected.Write() == Crowd::Count);
        NetPlacementWriter& placements = crowd.bed.server.replication->Placements();
        ::rocks::test::NFailAllocator& failing = crowd.bed.server.failing;
        const ScopedNetAllocatorOverride memory(failing);
        REQUIRE(placements.Take());
        const uint64 before = placements.WrittenAtOnce();
        failing.FailFromAttempt(attempt);
        (void)placements.Update();
        isReached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const uint64 written = placements.WrittenAtOnce() - before;
        CHECK((written == 0 || written == Crowd::Count));
        slowest += written == 0 ? 1 : 0;
        partial += isReached && written != 0 ? 1 : 0;
        CHECK(IsSame(crowd, expected));
    }

    CHECK((slowest != 0 && partial != 0));
}

// 두 번 꺼냈을 수 있는 것을 적지 못하면 그 패스는 모두 한 단계씩 쓴다. 다음 패스는 여느 때와 같다.
TEST(NetPlacementBlocks_UnnotedRepeatsGoStepByStep) {
    bool isLost = false;
    for (uint64 attempt = 1; !isLost && attempt < 8; ++attempt) {
        // 적을 자리를 아직 잡지 않은 World여야 한다.
        ServerWorld server;
        World& world = *server.world;
        const ObjectHandle actor = server.Spawn(PlacedType(), true);
        server.Frame();
        server.Send();
        NetPlacementWriter& placements = server.replication->Placements();
        MoveActor(world, actor, Vec3d(1.0, 0.0, 0.0));
        REQUIRE(placements.Take());
        MoveActor(world, actor, Vec3d(2.0, 0.0, 0.0));
        server.failing.FailOnAttempt(attempt);
        const bool isTaken = placements.Take().IsOk();
        isLost = isTaken && server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        if (!isLost) {
            REQUIRE(!isTaken);
            continue;
        }

        const uint64 before = placements.WrittenAtOnce();
        (void)placements.Update();
        CHECK(placements.WrittenAtOnce() == before);
        CHECK(WrittenOf(server, actor).placement.location == Vec3d(2.0, 0.0, 0.0));
        MoveActor(world, actor, Vec3d(3.0, 0.0, 0.0));
        server.Send();
        CHECK(placements.WrittenAtOnce() == before + 1);
    }

    CHECK(isLost);
}

// 게임이 재정의한 Velocity는 앞뒤 차례의 것과 자기를 무엇으로든 바꿀 수 있다. 한 단계씩 쓰는 것과
// 결과가 같다. 바꾼 것과 그 뒤의 것은 한 단계씩 쓴다.
TEST(NetPlacementBlocks_VelocityMayChangeAnything) {
    enum class Act : uint8 {
        Nothing,
        Move,
        Attach,
        Detach,
        Root,
        Hide,
        Filter,
        Stop,
        Restart,
        Destroy,
        NotFinite,
        Unfollow,
        DestroyRoot,
        StopHub,
        DestroyHub,
        Count
    };
    constexpr uint32 Count = 5;
    constexpr uint32 Caller = 2;
    struct Play {
        explicit Play(bool atOnce, bool isRiding) noexcept : hubs{SpawnHub(bed), SpawnHub(bed)} {
            bed.server.replication->SetReadsAtOnce(atOnce);
            for (ObjectHandle& actor : actors) {
                actor = bed.Spawn(10.0);
                if (isRiding) {
                    AttachActor(bed.world, actor, RootOf(bed.world, hubs[0]));
                }
            }

            bed.Pass(2);
        }

        void Do() noexcept {
            World& world = bed.world;
            const ObjectHandle actor = actors[target];
            NetServerReplication& server = bed.server.Server();
            switch (act) {
            case Act::Move:
                MoveActor(world, actor, Vec3d(77.0, 0.0, 0.0));
                break;
            case Act::Attach:
                AttachActor(world, actor, RootOf(world, hubs[1]));
                break;
            case Act::Detach:
                DetachActor(world, actor);
                break;
            case Act::Root: {
                auto root = world.AddComponent<SceneComponent>(actor);
                REQUIRE(root);
                CHECK(world.With<Actor>(actor, [&](Actor& self) noexcept {
                    CHECK(self.SetRootComponent(root.Value()));
                }));
                MoveActor(world, actor, Vec3d(78.0, 0.0, 0.0));
                break;
            }
            case Act::Hide:
                CHECK(world.With<SceneComponent>(RootOf(world, actor),
                                                 [](SceneComponent& scene) noexcept {
                                                     CHECK(scene.SetAbsolute(true, true, true));
                                                 }));
                break;
            case Act::Filter:
                CHECK(server.SetFilter(server.Find(hubs[0]), NetObjectFilter::OwnerOnly, true));
                break;
            case Act::Stop:
                CHECK(bed.server.SetReplicated(actor, false));
                break;
            case Act::Restart:
                CHECK(bed.server.SetReplicated(actor, false));
                CHECK(bed.server.SetReplicated(actor, true));
                break;
            case Act::Destroy:
                CHECK(world.DestroyActor(actor));
                break;
            case Act::NotFinite:
                SetSpeed(world, actor, Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0));
                break;
            case Act::Unfollow:
                CHECK(world.With<Actor>(
                    actor, [](Actor& self) noexcept { CHECK(self.SetReplicateTransform(false)); }));
                break;
            case Act::DestroyRoot:
                CHECK(world.DestroyComponent(RootOf(world, actor)));
                break;
            case Act::StopHub:
                CHECK(bed.server.SetReplicated(hubs[0], false));
                break;
            case Act::DestroyHub:
                CHECK(world.DestroyActor(hubs[0]));
                break;
            case Act::Nothing:
            case Act::Count:
                break;
            }
        }

        // 빠른 길로 간 수다.
        uint64 Pass(uint32 pass) noexcept {
            const ScopedNetAllocatorOverride memory(bed.server.failing);
            World& world = bed.world;
            for (const ObjectHandle actor : actors) {
                if (world.HasActor(actor) && !RootOf(world, actor).IsNull()) {
                    MoveActor(world, actor, Vec3d(20.0 + pass, 0.0, 0.0));
                }
            }

            const uint64 before = AtOnce(bed);
            PlacedActor::SetVelocityHook(
                [](const PlacedActor& self, void* user) noexcept {
                    auto& play = *static_cast<Play*>(user);
                    if (self.Handle() == play.actors[Caller] && !play.isDone) {
                        play.isDone = true;
                        play.Do();
                    }
                },
                this);
            bed.Pass();
            PlacedActor::SetVelocityHook(nullptr, nullptr);
            return AtOnce(bed) - before;
        }

        RangeBed bed;
        ObjectHandle hubs[2];
        ObjectHandle actors[Count];
        Act act = Act::Nothing;
        uint32 target = 0;
        bool isDone = true;
    };
    for (uint8 number = 0; number < static_cast<uint8>(Act::Count); ++number) {
        for (const bool isRiding : {false, true}) {
            for (const uint32 target : {1u, Caller, 3u}) {
                Play fast(true, isRiding);
                Play slow(false, isRiding);
                for (Play* play : {&fast, &slow}) {
                    play->act = static_cast<Act>(number);
                    play->target = target;
                    play->isDone = false;
                }

                bool same = true;
                // 기록은 나중에 만든 쪽이 모두 받으므로 나눠 센다.
                const auto errors = [&]() noexcept {
                    return fast.bed.logs.errors + slow.bed.logs.errors;
                };
                uint64 fastErrors = 0;
                uint64 slowErrors = 0;
                for (uint32 pass = 0; pass < 3; ++pass) {
                    const uint64 before = errors();
                    const uint64 written = fast.Pass(pass);
                    const uint64 between = errors();
                    CHECK(slow.Pass(pass) == 0);
                    fastErrors += between - before;
                    slowErrors += errors() - between;
                    for (uint32 at = 0; at < Count; ++at) {
                        same = IsSame(WrittenOf(fast.bed.server, fast.actors[at]),
                                      WrittenOf(slow.bed.server, slow.actors[at])) &&
                               same;
                    }

                    if (pass == 0) {
                        CHECK((fast.isDone && slow.isDone));
                        // 떨어진 것을 떼는 것은 아무것도 바꾸지 않는다. 끈 것만 빠지고, 거기에
                        // 붙은 것이 없으면 나머지의 값은 그대로다.
                        const Act act = static_cast<Act>(number);
                        const bool isPlain =
                            act == Act::Nothing ||
                            ((act == Act::Detach || act == Act::StopHub) && !isRiding);
                        const uint64 wanted = isPlain            ? Count
                                              : act == Act::Stop ? Count - (target < Caller ? 0 : 1)
                                                                 : Caller;
                        if (written != wanted) {
                            printf("  act %u riding %d target %u: %u at once\n", number, isRiding,
                                   target, static_cast<uint32>(written));
                            CHECK(false);
                        }
                    }
                }

                if (!same) {
                    printf("  act %u riding %d target %u differs\n", number, isRiding, target);
                }

                CHECK(same);
                CHECK(fastErrors == slowErrors);
            }
        }
    }
}

// 부를 때마다 답을 바꾸거나 뒤 차례의 것을 옮기는 Velocity도 하나에 한 번만 불린다. 두 길의 결과가
// 같다. 부모만 움직인 것에는 부르지 않는다.
TEST(NetPlacementBlocks_VelocityIsReadOnce) {
    struct Play {
        Play(bool atOnce, bool movesOthers) noexcept
            : hub(SpawnHub(bed)), actors{bed.Spawn(0.0), bed.Spawn(0.0), bed.Spawn(0.0)},
              isMover(movesOthers) {
            bed.server.replication->SetReadsAtOnce(atOnce);
            AttachActor(bed.world, actors[0], RootOf(bed.world, hub));
            bed.Pass(2);
        }

        void Pass(bool isHubOnly) noexcept {
            const ScopedNetAllocatorOverride memory(bed.server.failing);
            if (isHubOnly) {
                MoveActor(bed.world, hub, Vec3d(++place, 0.0, 0.0));
            } else {
                for (const ObjectHandle actor : actors) {
                    MoveActor(bed.world, actor, Vec3d(++place, 0.0, 0.0));
                }
            }

            PlacedActor::SetVelocityHook(
                [](const PlacedActor& self, void* user) noexcept {
                    auto& play = *static_cast<Play*>(user);
                    ++play.calls;
                    if (play.isMover) {
                        const double x = LocationOf(play.bed.world, play.actors[2]).x;
                        MoveActor(play.bed.world, play.actors[2], Vec3d(x + 1.0, 0.0, 0.0));
                    } else {
                        SetSpeed(play.bed.world, self.Handle(), Vec3d(play.calls, 0.0, 0.0));
                    }
                },
                this);
            REQUIRE(bed.server.replication->Placements().Take());
            (void)bed.server.replication->Placements().Update();
            PlacedActor::SetVelocityHook(nullptr, nullptr);
        }

        RangeBed bed;
        ObjectHandle hub;
        ObjectHandle actors[3];
        bool isMover;
        double place = 0.0;
        uint32 calls = 0;
    };
    for (const bool movesOthers : {false, true}) {
        Play fast(true, movesOthers);
        Play slow(false, movesOthers);
        for (uint32 pass = 0; pass < 6; ++pass) {
            const uint32 before = slow.calls;
            fast.Pass(pass % 3 == 2);
            slow.Pass(pass % 3 == 2);
            CHECK((slow.calls > before && fast.calls == slow.calls));
            for (uint32 at = 0; at < 3; ++at) {
                CHECK(IsSame(WrittenOf(fast.bed.server, fast.actors[at]),
                             WrittenOf(slow.bed.server, slow.actors[at])));
            }
        }
    }

    // 부모만 움직인 것이다.
    for (const bool atOnce : {true, false}) {
        Play play(atOnce, true);
        play.Pass(true);
        CHECK(play.calls == 1); // 부모의 것이다
    }
}

// 쓰는 동안 복제를 끝내면 그 안에서 더 꺼낼 수 있다. 꺼낸 것은 다음 패스가 쓰고 잃지 않는다.
TEST(NetPlacementBlocks_NestedTakesAreWrittenNextPass) {
    for (const bool atOnce : {true, false}) {
        RangeBed bed;
        World& world = bed.world;
        bed.server.replication->SetReadsAtOnce(atOnce);
        const ObjectHandle first = bed.Spawn(0.0);
        const ObjectHandle caller = bed.Spawn(0.0);
        const ObjectHandle gone = bed.Spawn(0.0);
        const ObjectHandle other = bed.Spawn(0.0);
        bed.Pass(2);
        SetSpeed(world, first, Vec3d(1.0, 0.0, 0.0));
        bed.Pass();
        const uint8 teleports = WrittenOf(bed.server, first).placement.teleports;
        struct Change {
            RangeBed& bed;
            ObjectHandle caller;
            ObjectHandle first;
            ObjectHandle gone;
            bool isDone = false;
        } change{.bed = bed, .caller = caller, .first = first, .gone = gone};
        MoveActor(world, first, Vec3d(1.0, 0.0, 0.0));
        MoveActor(world, caller, Vec3d(1.0, 0.0, 0.0));
        PlacedActor::SetVelocityHook(
            [](const PlacedActor& self, void* user) noexcept {
                auto& change = *static_cast<Change*>(user);
                if (self.Handle() == change.caller && !change.isDone) {
                    change.isDone = true;
                    // 이미 쓴 것이 순간이동한다. 끝내는 일이 그것을 꺼낸다.
                    TeleportActor(change.bed.world, change.first, Vec3d(2.0, 0.0, 0.0));
                    CHECK(change.bed.server.Stop(change.gone, true));
                }
            },
            &change);
        NetPlacementWriter& placements = bed.server.replication->Placements();
        REQUIRE(placements.Take());
        (void)placements.Update();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        REQUIRE(change.isDone);
        REQUIRE((placements.Taken().Size() == 1 && placements.Taken()[0].actor == first));
        CHECK(WrittenOf(bed.server, first).placement.location == Vec3d(1.0, 0.0, 0.0));

        // 앞에 꺼낸 것과 이번에 꺼낸 것을 차례로 쓴다.
        MoveActor(world, first, Vec3d(3.0, 0.0, 0.0));
        MoveActor(world, other, Vec3d(3.0, 0.0, 0.0));
        uint64 before = AtOnce(bed);
        REQUIRE(placements.Take());
        (void)placements.Update();
        CHECK((placements.Taken().IsEmpty() && AtOnce(bed) == before));
        const Written now = WrittenOf(bed.server, first);
        CHECK((now.placement.location == Vec3d(3.0, 0.0, 0.0) &&
               now.placement.teleports == NetPlacement::NextCount(teleports)));
        CHECK(WrittenOf(bed.server, other).placement.location == Vec3d(3.0, 0.0, 0.0));
        CHECK(WrittenOf(bed.server, caller).placement.location == Vec3d(1.0, 0.0, 0.0));

        SetSpeed(world, first, Vec3d());
        MoveActor(world, other, Vec3d(4.0, 0.0, 0.0));
        before = AtOnce(bed);
        bed.Pass();
        CHECK(AtOnce(bed) == before + (atOnce ? 2 : 0));
        CHECK(WrittenOf(bed.server, first).velocity == Vec3d());
    }
}

// 거리에 알리려고 월드 자리를 읽을 때도 부모의 GetSocketTransform이 불린다. 거기서 바꾼 뒤 차례의
// 것은 바뀐 대로 나간다.
TEST(NetPlacementBlocks_DistancesMayChangeLaterActors) {
    enum class Act : uint8 {
        Move,
        Attach,
        Stop,
        Destroy,
        Filter,
        Count
    };
    struct Play {
        Play(bool atOnce, Act what) noexcept
            : hubs{SpawnHub(bed), SpawnHub(bed), SpawnHub(bed)}, first(bed.Spawn(0.0)),
              later(bed.Spawn(0.0)), act(what) {
            World& world = bed.world;
            bed.server.replication->SetReadsAtOnce(atOnce);
            // 붙는 동안에도 부르므로 붙인 뒤에 hook을 건다.
            AttachActor(world, first, MountOf(world, hubs[0]), "Grip");
            AttachActor(world, later, RootOf(world, hubs[1]));
            bed.Pass(2);
            CHECK(WrittenOf(bed.server, first).placement.mode == NetPlacementMode::Attached);
        }

        void Do() noexcept {
            NetServerReplication& server = bed.server.Server();
            switch (act) {
            case Act::Move:
                MoveActor(bed.world, later, Vec3d(9.0, 0.0, 0.0));
                break;
            case Act::Attach:
                AttachActor(bed.world, later, RootOf(bed.world, hubs[2]));
                break;
            case Act::Stop:
                CHECK(bed.server.Stop(later, true));
                break;
            case Act::Destroy:
                CHECK(bed.world.DestroyActor(later));
                break;
            case Act::Filter:
                CHECK(server.SetFilter(server.Find(hubs[1]), NetObjectFilter::OwnerOnly, true));
                break;
            case Act::Count:
                break;
            }
        }

        void Update() noexcept {
            const ScopedNetAllocatorOverride memory(bed.server.failing);
            MoveActor(bed.world, first, Vec3d(5.0, 0.0, 0.0));
            MoveActor(bed.world, later, Vec3d(5.0, 0.0, 0.0));
            NetPlacementWriter& placements = bed.server.replication->Placements();
            REQUIRE(placements.Take());
            PlacedArm::SetSocketHook(
                [](const PlacedArm&, void* user) noexcept {
                    auto& play = *static_cast<Play*>(user);
                    if (!play.isDone) {
                        play.isDone = true;
                        play.Do();
                    }
                },
                this);
            (void)placements.Update();
            PlacedArm::SetSocketHook(nullptr, nullptr);
        }

        void Pass() noexcept {
            const ScopedNetAllocatorOverride memory(bed.server.failing);
            bed.Pass();
        }

        RangeBed bed;
        ObjectHandle hubs[3];
        ObjectHandle first;
        ObjectHandle later;
        Act act;
        bool isDone = false;
    };
    for (uint8 number = 0; number < static_cast<uint8>(Act::Count); ++number) {
        Play fast(true, static_cast<Act>(number));
        Play slow(false, static_cast<Act>(number));
        const uint64 before = AtOnce(fast.bed);
        fast.Update();
        slow.Update();
        CHECK((fast.isDone && slow.isDone && AtOnce(fast.bed) == before + 1));
        for (uint32 pass = 0; pass < 3; ++pass) {
            if (!IsSame(WrittenOf(fast.bed.server, fast.later),
                        WrittenOf(slow.bed.server, slow.later))) {
                printf("  act %u pass %u differs\n", number, pass);
                CHECK(false);
            }

            fast.Pass();
            slow.Pass();
        }
    }
}

// 쓰는 동안 뒤 차례의 것을 끝내도 마지막 배치에 그 순간이동이 든다.
TEST(NetPlacementBlocks_StoppingKeepsATeleportNotYetWritten) {
    RangeBed bed;
    World& world = bed.world;
    const ObjectHandle first = bed.Spawn(0.0);
    const ObjectHandle later = bed.Spawn(0.0);
    bed.Pass(2);
    const ObjectHandle transform = bed.server.Server().Parts(bed.server.Find(later))[1].object;
    const auto teleports = [&]() noexcept {
        auto read = world.With<NetTransform>(
            transform, [](NetTransform& value) noexcept { return value.Placement().teleports; });
        CHECK(read);
        return read ? read.Value() : uint8{0};
    };
    const uint8 before = teleports();
    struct Change {
        RangeBed& bed;
        ObjectHandle first;
        ObjectHandle later;
        bool isDone = false;
    } change{.bed = bed, .first = first, .later = later};
    MoveActor(world, first, Vec3d(1.0, 0.0, 0.0));
    TeleportActor(world, later, Vec3d(30.0, 0.0, 0.0));
    REQUIRE(bed.server.replication->Placements().Take());
    PlacedActor::SetVelocityHook(
        [](const PlacedActor& self, void* user) noexcept {
            auto& change = *static_cast<Change*>(user);
            if (self.Handle() == change.first && !change.isDone) {
                change.isDone = true;
                CHECK(change.bed.server.Stop(change.later, true));
            }
        },
        &change);
    (void)bed.server.replication->Placements().Update();
    PlacedActor::SetVelocityHook(nullptr, nullptr);
    CHECK((change.isDone && teleports() == NetPlacement::NextCount(before)));
}

} // namespace rocks::net::test::net_placement_blocks_tests_file
