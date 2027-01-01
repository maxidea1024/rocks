#include "NetInterestTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 속도가 있는 Actor는 이동이 적히지 않아도 패스마다 다시 읽는다. 멈춘 뒤의 0이 나가야 한다
// (Docs/Design/GameNetworking 7.48절).
namespace rocks::net::test::net_placement_moving_tests_file {

namespace {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;

NetPlacementWriter& PlacementsOf(RangeBed& bed) noexcept {
    return bed.server.replication->Placements();
}

template <class Read>
void ReadTransform(RangeBed& bed, ObjectHandle actor, Read&& read) noexcept {
    CHECK(bed.world.With<NetTransform>(
        PlacementsOf(bed).TransformOf(bed.server.Server().Find(actor)), read));
}

Vec3d SentVelocity(RangeBed& bed, ObjectHandle actor) noexcept {
    Vec3d velocity;
    ReadTransform(bed, actor, [&](NetTransform& state) noexcept { velocity = state.Velocity(); });
    return velocity;
}

NetPlacement SentPlace(RangeBed& bed, ObjectHandle actor) noexcept {
    NetPlacement place;
    ReadTransform(bed, actor, [&](NetTransform& state) noexcept { place = state.Placement(); });
    return place;
}

// World에 적힌 이동의 수다. 적힌 것은 그대로 둔다.
usize CountMoves(RangeBed& bed) noexcept {
    Array<MovedActor> moved(bed.server.allocator);
    CHECK(bed.world.TakeMovedActors(moved));
    for (const MovedActor& entry : moved) {
        bed.world.MarkActorMoved(entry);
    }

    return moved.Size();
}

// 처음에는 이동으로 적혀야 읽는다.
void SetSpeed(World& world, ObjectHandle actor, double speed) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [speed](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(Vec3d(speed, 0.0, 0.0));
    }));
}

void StartMoving(RangeBed& bed, ObjectHandle actor, double speed) noexcept {
    SetSpeed(bed.world, actor, speed);
}

// 이동으로 적히지 않게 속도를 바꾼다. 물리 body가 멈출 때와 같다.
void SetSpeedQuietly(World& world, Allocator& allocator, ObjectHandle actor,
                     double speed) noexcept {
    Array<MovedActor> before(allocator);
    Array<MovedActor> after(allocator);
    CHECK(world.TakeMovedActors(before));
    SetSpeed(world, actor, speed);
    CHECK(world.TakeMovedActors(after));
    for (const MovedActor& entry : before) {
        world.MarkActorMoved(entry);
    }
}

void SetSpeedQuietly(RangeBed& bed, ObjectHandle actor, double speed) noexcept {
    SetSpeedQuietly(bed.world, bed.server.allocator, actor, speed);
}

ObjectHandle SpawnHub(RangeBed& bed) noexcept {
    const ObjectHandle hub = bed.Spawn(0.0);
    CHECK(bed.server.SetFilter(hub, NetFilterKind::Always));
    return hub;
}

} // namespace

// 속도가 있는 동안 패스마다 읽고, 멈추면 0을 한 번 쓰고 그만 읽는다. World에는 적지 않는다.
TEST(NetPlacementMoving_StoppingWritesZeroOnce) {
    for (const bool isAttached : {false, true}) {
        for (const bool atOnce : {true, false}) {
            RangeBed bed;
            bed.server.replication->SetReadsAtOnce(atOnce);
            const ObjectHandle hub = SpawnHub(bed);
            const ObjectHandle mover = bed.Spawn(0.0);
            if (isAttached) {
                AttachActor(bed.world, mover, RootOf(bed.world, hub));
            }

            bed.Pass(2);
            CHECK(PlacementsOf(bed).MovingCount() == 0);
            StartMoving(bed, mover, 5.0);
            bed.Pass();
            uint32 calls = 0;
            PlacedActor::SetVelocityHook(
                [](const PlacedActor&, void* user) noexcept { ++*static_cast<uint32*>(user); },
                &calls);
            for (uint32 pass = 1; pass <= 3; ++pass) {
                CHECK((PlacementsOf(bed).MovingCount() == 1 && CountMoves(bed) == 0));
                SetSpeedQuietly(bed, mover, pass);
                bed.Pass();
                CHECK((calls == pass && SentVelocity(bed, mover) == Vec3d(pass, 0.0, 0.0)));
            }

            SetSpeedQuietly(bed, mover, 0.0);
            bed.Pass();
            CHECK((calls == 4 && SentVelocity(bed, mover) == Vec3d()));
            CHECK((PlacementsOf(bed).MovingCount() == 0 && CountMoves(bed) == 0));
            bed.Pass();
            CHECK(calls == 4);
            PlacedActor::SetVelocityHook(nullptr, nullptr);
        }
    }
}

// 움직이기도 한 것은 한 번만 읽는다. 여럿 가운데 움직이지 않은 것만 따로 읽는다.
TEST(NetPlacementMoving_MovedOnesAreReadOnce) {
    constexpr uint32 Count = 150;
    RangeBed bed;
    Array<ObjectHandle> actors(bed.server.allocator);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(actors.TryPushBack(bed.Spawn(index)));
    }

    bed.Pass(2);
    for (const ObjectHandle actor : actors) {
        StartMoving(bed, actor, 1.0);
    }

    bed.Pass();
    CHECK(PlacementsOf(bed).MovingCount() == Count);
    uint32 calls = 0;
    PlacedActor::SetVelocityHook(
        [](const PlacedActor&, void* user) noexcept { ++*static_cast<uint32*>(user); }, &calls);
    for (uint32 index = 0; index < Count; ++index) {
        SetSpeedQuietly(bed, actors[index], index % 2 == 0 ? 0.0 : 2.0);
        if (index % 3 == 0) {
            MoveActor(bed.world, actors[index], Vec3d(index, 7.0, 0.0));
        }
    }

    const uint64 before = PlacementsOf(bed).WrittenAtOnce();
    bed.Pass();
    PlacedActor::SetVelocityHook(nullptr, nullptr);
    CHECK((calls == Count && PlacementsOf(bed).WrittenAtOnce() - before == Count));
    CHECK(PlacementsOf(bed).MovingCount() == Count / 2);
    for (uint32 index = 0; index < Count; ++index) {
        CHECK(SentVelocity(bed, actors[index]).x == (index % 2 == 0 ? 0.0 : 2.0));
        CHECK(SentPlace(bed, actors[index]).location.y == (index % 3 == 0 ? 7.0 : 0.0));
    }
}

// 부모만 움직인 패스에 멈췄다. 쓸 자리는 없지만 0은 나간다.
TEST(NetPlacementMoving_StoppingWhileCarriedWritesZero) {
    for (const bool atOnce : {true, false}) {
        RangeBed bed;
        bed.server.replication->SetReadsAtOnce(atOnce);
        const ObjectHandle hub = SpawnHub(bed);
        const ObjectHandle rider = bed.Spawn(0.0);
        AttachActor(bed.world, rider, RootOf(bed.world, hub));
        bed.Pass(2);
        StartMoving(bed, rider, 5.0);
        bed.Pass();
        SetSpeedQuietly(bed, rider, 0.0);
        MoveActor(bed.world, hub, Vec3d(10.0, 0.0, 0.0));
        CHECK(CountMoves(bed) == 2);
        bed.Pass();
        CHECK((SentVelocity(bed, rider) == Vec3d() && PlacementsOf(bed).MovingCount() == 0));
        MoveActor(bed.world, hub, Vec3d(20.0, 0.0, 0.0));
        const uint64 before = PlacementsOf(bed).WrittenAtOnce();
        bed.Pass();
        CHECK(PlacementsOf(bed).WrittenAtOnce() - before == (atOnce ? 2 : 0));
    }
}

// 등록을 풀거나 없어진 것은 버린다. 다시 등록해도 여느 것과 같다. 속도를 읽는 동안 그래도 같다.
TEST(NetPlacementMoving_GoneOnesAreLeft) {
    for (const bool isInside : {false, true}) {
        RangeBed bed;
        World& world = bed.world;
        const ObjectHandle actors[] = {bed.Spawn(0.0), bed.Spawn(0.0), bed.Spawn(0.0),
                                       bed.Spawn(0.0)};
        bed.Pass(2);
        for (const ObjectHandle actor : actors) {
            StartMoving(bed, actor, 1.0);
        }

        bed.Pass();
        struct Change {
            RangeBed& bed;
            const ObjectHandle (&actors)[4];
            bool isDone = false;

            void Do() noexcept {
                isDone = true;
                CHECK(bed.server.SetReplicated(actors[1], false));
                CHECK(bed.world.DestroyActor(actors[2]));
                CHECK(bed.server.SetReplicated(actors[3], false));
                CHECK(bed.server.SetReplicated(actors[3], true));
            }
        } change{.bed = bed, .actors = actors};
        if (isInside) {
            PlacedActor::SetVelocityHook(
                [](const PlacedActor&, void* user) noexcept {
                    if (auto& change = *static_cast<Change*>(user); !change.isDone) {
                        change.Do();
                    }
                },
                &change);
        } else {
            change.Do();
        }

        bed.Pass();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        REQUIRE(change.isDone);
        bed.Pass();
        CHECK((world.HasActor(actors[0]) && PlacementsOf(bed).MovingCount() == 2));
        for (const ObjectHandle actor : {actors[0], actors[3]}) {
            SetSpeedQuietly(bed, actor, 0.0);
        }

        bed.Pass();
        CHECK(PlacementsOf(bed).MovingCount() == 0);
        CHECK((SentVelocity(bed, actors[0]) == Vec3d() && SentVelocity(bed, actors[3]) == Vec3d()));
        CHECK(bed.logs.errors == 0);
    }
}

// 적거나 모을 메모리가 어디서 없어도 멈춘 뒤의 0은 나간다. World에 적어 다음 패스에 읽는다.
TEST(NetPlacementMoving_FailuresStillWriteZero) {
    for (const bool isStopping : {false, true}) {
        uint32 kept = 0;
        bool isReached = true;
        for (uint64 attempt = 1; isReached; ++attempt) {
            REQUIRE(attempt < 100);
            RangeBed bed;
            const ObjectHandle movers[] = {bed.Spawn(0.0), bed.Spawn(0.0)};
            bed.Pass(2);
            for (const ObjectHandle mover : movers) {
                StartMoving(bed, mover, 5.0);
            }

            NetPlacementWriter& placements = PlacementsOf(bed);
            const auto fail = [&]() noexcept {
                REQUIRE(placements.Take());
                bed.server.failing.FailFromAttempt(attempt);
                (void)placements.Update();
                isReached = bed.server.failing.Attempts() >= attempt;
                bed.server.failing.DisableFailure();
                kept += CountMoves(bed) != 0 ? 1 : 0;
            };
            if (isStopping) {
                bed.Pass();
            } else {
                fail();
            }

            for (const ObjectHandle mover : movers) {
                SetSpeedQuietly(bed, mover, 0.0);
            }

            if (isStopping) {
                fail();
            }

            bed.Pass();
            CHECK((SentVelocity(bed, movers[0]) == Vec3d() &&
                   SentVelocity(bed, movers[1]) == Vec3d()));
            CHECK((placements.MovingCount() == 0 && CountMoves(bed) == 0));
        }

        CHECK(kept != 0);
    }
}

// 다시 붙다가 메모리가 없어 쓰지 못한 것은 그 패스에 더 쓰지 않는다. 쓰면 앞의 부모를 가리킨 채 새
// 부모에서의 자리가 나간다. 다음 패스에 바로잡힌다.
TEST(NetPlacementMoving_FailedLinksAreNotWrittenAgain) {
    // 한 번만 실패하면 뒤 바퀴를 돌 메모리는 있다.
    for (const bool failsOnce : {true, false}) {
        uint32 failures = 0;
        bool isReached = true;
        for (uint64 attempt = 1; isReached; ++attempt) {
            REQUIRE(attempt < 100);
            RangeBed bed;
            World& world = bed.world;
            const ObjectHandle hubs[] = {SpawnHub(bed), SpawnHub(bed)};
            const ObjectHandle mover = SpawnHub(bed);
            auto stand = world.AddComponent<PlacedMount>(mover);
            auto other = world.AddComponent<PlacedMount>(hubs[1]);
            REQUIRE((stand && other));
            AttachActor(world, mover, RootOf(world, hubs[0]));
            MoveActor(world, mover, Vec3d(1.0, 0.0, 0.0));
            AttachActor(world, hubs[1], stand.Value());
            bed.Pass(2);
            StartMoving(bed, mover, 5.0);
            bed.Pass();
            REQUIRE((PlacementsOf(bed).MovingCount() == 1 &&
                     SentPlace(bed, mover).parent.Handle() == hubs[0]));
            REQUIRE(SentPlace(bed, hubs[1]).parent.Handle() == mover);
            // 서로의 다른 component에 붙으면 하나는 월드 자리로 보낸다. 그것을 적을 메모리가 든다.
            AttachActor(world, mover, other.Value());
            MoveActor(world, mover, Vec3d(2.0, 0.0, 0.0));
            REQUIRE(PlacementsOf(bed).Take());
            if (failsOnce) {
                bed.server.failing.FailOnAttempt(attempt);
            } else {
                bed.server.failing.FailFromAttempt(attempt);
            }

            (void)PlacementsOf(bed).Update();
            isReached = bed.server.failing.Attempts() >= attempt;
            bed.server.failing.DisableFailure();
            const NetPlacement now = SentPlace(bed, mover);
            const bool isOld = now.parent.Handle() == hubs[0];
            failures += isOld ? 1 : 0;
            CHECK(now.location == Vec3d(isOld ? 1.0 : 2.0, 0.0, 0.0));
            bed.Pass();
            const NetPlacement fixed = SentPlace(bed, mover);
            CHECK(
                (fixed.mode == NetPlacementMode::World && fixed.location == Vec3d(2.0, 0.0, 0.0)));
            CHECK((SentVelocity(bed, mover) == Vec3d(5.0, 0.0, 0.0) &&
                   PlacementsOf(bed).MovingCount() == 1));
        }

        CHECK(failures != 0);
    }
}

// 앞의 것을 쓰는 동안 게임이 속도만 있는 것을 다른 데 붙였다. 앞에 쓴 부모를 믿지 않는다.
TEST(NetPlacementMoving_ChangesWhileWritingAreSeen) {
    for (const uint32 kind : {0u, 1u, 2u, 3u}) {
        const bool isWalkerStill = (kind & 2) != 0;
        RangeBed bed;
        World& world = bed.world;
        bed.server.replication->SetReadsAtOnce((kind & 1) != 0);
        const ObjectHandle hubs[] = {SpawnHub(bed), SpawnHub(bed)};
        const ObjectHandle walker = bed.Spawn(0.0);
        const ObjectHandle rider = bed.Spawn(0.0);
        AttachActor(world, rider, RootOf(world, hubs[0]));
        bed.Pass(2);
        if (isWalkerStill) {
            StartMoving(bed, walker, 5.0);
        }

        StartMoving(bed, rider, 5.0);
        bed.Pass();
        struct Change {
            World& world;
            ObjectHandle walker;
            ObjectHandle rider;
            ObjectHandle hub;
        } change{.world = world, .walker = walker, .rider = rider, .hub = hubs[1]};
        PlacedActor::SetVelocityHook(
            [](const PlacedActor& self, void* user) noexcept {
                const auto& change = *static_cast<const Change*>(user);
                if (self.Handle() == change.walker) {
                    AttachActor(change.world, change.rider, RootOf(change.world, change.hub));
                    MoveActor(change.world, change.rider, Vec3d(3.0, 0.0, 0.0));
                }
            },
            &change);
        if (!isWalkerStill) {
            MoveActor(world, walker, Vec3d(1.0, 0.0, 0.0));
        }

        REQUIRE(PlacementsOf(bed).Take());
        REQUIRE(PlacementsOf(bed).Taken().Size() == (isWalkerStill ? 0 : 1));
        (void)PlacementsOf(bed).Update();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        const NetPlacement now = SentPlace(bed, rider);
        CHECK((now.parent.Handle() == hubs[1] && now.location == Vec3d(3.0, 0.0, 0.0)));
    }
}

// 한 패스에 두 번 꺼낸 것도 하나로 센다.
TEST(NetPlacementMoving_RepeatedOnesAreKeptOnce) {
    RangeBed bed;
    const ObjectHandle mover = bed.Spawn(0.0);
    bed.Pass(2);
    StartMoving(bed, mover, 5.0);
    for (const double place : {1.0, 2.0}) {
        MoveActor(bed.world, mover, Vec3d(place, 0.0, 0.0));
        REQUIRE(PlacementsOf(bed).Take());
    }

    REQUIRE(PlacementsOf(bed).Taken().Size() == 2);
    (void)PlacementsOf(bed).Update();
    CHECK(PlacementsOf(bed).MovingCount() == 1);
}

// 자리를 쓰는 동안 순간이동한 것은 새 자리와 순간이동 횟수가 함께 나간다. 따로 나가면 받는 쪽이 그
// 사이를 이어 움직인다.
TEST(NetPlacementMoving_TeleportsGoWithTheirPlace) {
    struct Play {
        // walker의 속도를 읽는 동안 rider를 순간이동시킨다.
        Play(bool atOnce, bool isAttached) noexcept
            : hub(SpawnHub(bed)), gone(bed.Spawn(0.0)), walker(bed.Spawn(0.0)),
              rider(bed.Spawn(0.0)) {
            bed.server.replication->SetReadsAtOnce(atOnce);
            if (isAttached) {
                AttachActor(bed.world, rider, RootOf(bed.world, hub));
            }

            bed.Pass(2);
        }

        RangeBed bed;
        ObjectHandle hub;
        ObjectHandle gone;
        ObjectHandle walker;
        ObjectHandle rider;
        bool isNested = false;
        bool isSelf = false;
        bool isDone = false;
    };
    for (uint32 kind = 0; kind < 64; ++kind) {
        const bool isRiderMoved = (kind & 4) != 0; // 꺼낸 것인지, 속도만 있는 것인지
        const bool isWalkerMoved = (kind & 8) != 0;
        Play play((kind & 1) != 0, (kind & 2) != 0);
        play.isNested = (kind & 16) != 0;
        play.isSelf = (kind & 32) != 0;
        RangeBed& bed = play.bed;
        for (const ObjectHandle actor : {play.walker, play.rider}) {
            StartMoving(bed, actor, 1.0);
        }

        bed.Pass();
        const uint8 teleports = SentPlace(bed, play.rider).teleports;
        if (isWalkerMoved) {
            MoveActor(bed.world, play.walker, Vec3d(1.0, 0.0, 0.0));
        }

        if (isRiderMoved) {
            MoveActor(bed.world, play.rider, Vec3d(1.0, 0.0, 0.0));
        }

        PlacedActor::SetVelocityHook(
            [](const PlacedActor& self, void* user) noexcept {
                auto& play = *static_cast<Play*>(user);
                if (!play.isDone && self.Handle() == (play.isSelf ? play.rider : play.walker)) {
                    play.isDone = true;
                    TeleportActor(play.bed.world, play.rider, Vec3d(9.0, 0.0, 0.0));
                    if (play.isNested) {
                        CHECK(play.bed.server.Stop(play.gone, true)); // 그 안에서 다시 꺼낸다
                    }
                }
            },
            &play);
        REQUIRE(PlacementsOf(bed).Take());
        (void)PlacementsOf(bed).Update();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        REQUIRE(play.isDone);
        const auto isWhole = [&]() noexcept {
            const NetPlacement now = SentPlace(bed, play.rider);
            return (now.location.x == 9.0) == (now.teleports != teleports);
        };
        CHECK(isWhole());
        bed.Pass(2);
        const NetPlacement last = SentPlace(bed, play.rider);
        if (!isWhole() || last.location.x != 9.0 ||
            last.teleports != NetPlacement::NextCount(teleports)) {
            printf("  kind %u: at %f after %u\n", kind, last.location.x,
                   last.teleports - teleports);
            CHECK(false);
        }
    }
}

// component도 같다. 앞의 것을 읽는 동안 부모의 GetSocketTransform이 뒤의 것을 순간이동시킨다.
TEST(NetPlacementMoving_PartsTeleportWithTheirPlace) {
    for (const uint32 kind : {0u, 1u, 2u, 3u}) {
        RangeBed bed;
        World& world = bed.world;
        bed.server.replication->SetReadsAtOnce((kind & 1) != 0);
        const ObjectHandle hub = SpawnHub(bed);
        const ObjectHandle first = ArmOf(world, bed.Spawn(0.0));
        const ObjectHandle later = ArmOf(world, bed.Spawn(0.0));
        FlagComponent(world, first);
        FlagComponent(world, later);
        bed.Pass(2);
        const auto place = [&]() noexcept {
            NetPlacement read;
            CHECK(world.With<NetComponentState>(
                bed.server.replication->Components().StateOf(later),
                [&](NetComponentState& state) noexcept { read = state.Placement(); }));
            return read;
        };
        const uint8 teleports = place().teleports;
        // 다시 붙은 것은 한 단계씩 쓰며 socket의 자리를 묻는다.
        AttachComponent(world, first, MountOf(world, hub), "Grip");
        MoveComponent(world, first, Vec3d(1.0, 0.0, 0.0));
        if ((kind & 2) != 0) {
            MoveComponent(world, later, Vec3d(1.0, 0.0, 0.0));
        }

        struct Change {
            World& world;
            ObjectHandle later;
            bool isDone = false;
        } change{.world = world, .later = later};
        PlacedArm::SetSocketHook(
            [](const PlacedArm&, void* user) noexcept {
                if (auto& change = *static_cast<Change*>(user); !change.isDone) {
                    change.isDone = true;
                    MoveComponent(change.world, change.later, Vec3d(9.0, 0.0, 0.0));
                    change.world.MarkComponentMoved(
                        MovedComponent{.component = change.later, .teleported = true});
                }
            },
            &change);
        bed.server.Send();
        PlacedArm::SetSocketHook(nullptr, nullptr);
        REQUIRE(change.isDone);
        const auto isWhole = [&]() noexcept {
            return (place().location.x == 9.0) == (place().teleports != teleports);
        };
        CHECK(isWhole());
        bed.Pass(2);
        CHECK((isWhole() && place().location.x == 9.0 &&
               place().teleports == NetPlacement::NextCount(teleports)));
    }
}

// 딸린 것은 언제나 한 단계씩 쓴다. 속도가 있는 동안 다시 읽고 멈추면 그만둔다.
TEST(NetPlacementMoving_CompanionsStopToo) {
    constexpr CrewMember Members[] = {{.replicated = true}, {.parent = 0}};
    CrewLink link;
    link.Open(Members);
    REQUIRE(link.IsCompanion(1));
    World& world = link.Server();
    const ObjectHandle companion = link.There(1);
    const NetPlacementWriter& placements = link.server.replication->Placements();
    const auto velocity = [&]() noexcept {
        Vec3d read;
        CHECK(world.With<NetTransform>(
            placements.TransformOf(link.IdOf(1)),
            [&](NetTransform& state) noexcept { read = state.Velocity(); }));
        return read;
    };
    SetSpeed(world, companion, 5.0);
    link.Settle();
    CHECK((velocity() == Vec3d(5.0, 0.0, 0.0) && placements.MovingCount() == 1));
    SetSpeedQuietly(world, link.server.allocator, companion, 0.0);
    link.Settle(1);
    CHECK((velocity() == Vec3d() && placements.MovingCount() == 0));
    CHECK(link.IsPlaced(1));
}

// 받는 연결을 끝까지 맞추지 못한 패스에는 속도만 있는 것을 읽지 않는다. 그 가운데 아직 맞추지 못한
// 것이 있을 수 있다. 맞춘 패스에 읽는다.
TEST(NetPlacementMoving_UnfollowedPassesWait) {
    constexpr CrewMember Members[] = {{.replicated = true}, {.parent = 0}, {.replicated = true}};
    CrewLink link;
    link.Open(Members);
    REQUIRE((link.IsCompanion(1) && !link.IsCompanion(2)));
    World& world = link.Server();
    const NetPlacementWriter& placements = link.server.replication->Placements();
    const auto velocity = [&]() noexcept {
        Vec3d read;
        CHECK(world.With<NetTransform>(
            placements.TransformOf(link.IdOf(2)),
            [&](NetTransform& state) noexcept { read = state.Velocity(); }));
        return read;
    };
    SetSpeed(world, link.There(2), 5.0);
    link.Settle();
    CHECK(placements.MovingCount() == 1);
    // 트럭의 필터 이름을 적을 메모리가 없으면 딸린 것이 따르지 못한다. Prepare를 부르기 앞이다.
    link.server.failing.FailFromAttempt(1);
    (void)link.server.SetFilter(link.There(0), NetFilterKind::Custom);
    link.server.failing.DisableFailure();
    SetSpeedQuietly(world, link.server.allocator, link.There(2), 0.0);
    ++link.server.tick;
    link.server.replication->Capture(link.server.tick,
                                     {.nowMs = uint64{link.server.tick} * 100, .tickMs = 100.0});
    CHECK((velocity() == Vec3d(5.0, 0.0, 0.0) && placements.MovingCount() == 1));
    link.Settle();
    CHECK((velocity() == Vec3d() && placements.MovingCount() == 0));
}

// 번호가 곧바로 다시 쓰여도 새것을 놓치지 않는다. 자리를 쓰는 동안 등록한 것도 그렇다.
TEST(NetPlacementMoving_ReusedNumbersAreNew) {
    for (const bool isInside : {false, true}) {
        ServerWorld server(NetServerReplicationDesc{.maxObjects = 4});
        World& world = *server.world;
        const ObjectHandle old = server.Spawn(PlacedType(), true);
        const ObjectHandle walker = server.Spawn(PlacedType(), true);
        const ObjectHandle third = server.Spawn(PlacedType(), true);
        const ObjectHandle fresh = server.Spawn(PlacedType(), false);
        server.Frame();
        server.Send();
        const NetPlacementWriter& placements = server.replication->Placements();
        const NetObjectId number = server.Find(old);
        REQUIRE((!number.IsNull() && !server.Find(third).IsNull()));
        for (const ObjectHandle actor : {old, walker, fresh}) {
            SetSpeed(world, actor, 5.0);
        }

        server.Send();
        CHECK(placements.MovingCount() == 2);
        struct Change {
            ServerWorld& server;
            ObjectHandle old;
            ObjectHandle walker;
            ObjectHandle fresh;
            bool isDone = false;

            void Do() noexcept {
                isDone = true;
                CHECK(server.SetReplicated(old, false));
                CHECK(server.SetReplicated(fresh, true));
                server.replication->Prepare();
            }
        } change{.server = server, .old = old, .walker = walker, .fresh = fresh};
        if (isInside) {
            // old를 쓴 뒤에 불린다.
            MoveActor(world, old, Vec3d(1.0, 0.0, 0.0));
            PlacedActor::SetVelocityHook(
                [](const PlacedActor& self, void* user) noexcept {
                    if (auto& change = *static_cast<Change*>(user);
                        !change.isDone && self.Handle() == change.walker) {
                        change.Do();
                    }
                },
                &change);
        } else {
            change.Do();
        }

        server.Send();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        REQUIRE(change.isDone);
        const NetObjectId now = server.Find(fresh);
        REQUIRE((now.Index() == number.Index() && now != number));
        server.Send();
        CHECK(placements.MovingCount() == 2);
        SetSpeedQuietly(world, server.allocator, fresh, 0.0);
        server.Send();
        CHECK(placements.MovingCount() == 1);
        CHECK(
            world.With<NetTransform>(placements.TransformOf(now), [](NetTransform& state) noexcept {
                CHECK(state.Velocity() == Vec3d());
            }));
    }
}

} // namespace rocks::net::test::net_placement_moving_tests_file
