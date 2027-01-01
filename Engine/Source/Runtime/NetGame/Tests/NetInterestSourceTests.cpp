#include "NetInterestTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <NetGame/NetTransform.generated.h>
#include <NetGame/NetTransform.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 거리로 거르는 데 쓰는 자리·반경·묶음을 World에서 읽는 규칙의
// 시험이다(Docs/Design/GameNetworking 7.14·7.15절). 연결 둘이 원점과 먼 곳을 보고 있다.
namespace rocks::net::test::net_interest_source_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;

namespace {

Result<void> SetFollows(ServerWorld& server, ObjectHandle actor, bool follows) noexcept {
    return server.world->With<Actor>(
        actor, [follows](Actor& value) noexcept { return value.SetReplicateTransform(follows); });
}

void SetAbsolute(World& world, ObjectHandle actor, bool absolute) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        return scene.SetAbsolute(absolute, false, false);
    }));
}

ObjectHandle AddLooseComponent(World& world, ObjectHandle actor) noexcept {
    auto added = world.AddComponent<SceneComponent>(actor);
    CHECK(added);
    return added ? added.Value() : ObjectHandle{};
}

} // namespace

// 반경 안으로 들어오면 가고, 1.1배를 넘으면 지연 뒤에 나간다. 순간이동은 그 패스에 간다.
TEST(NetInterestSource_WalkersComeAndGo) {
    RangeBed bed;
    const ObjectHandle walker = bed.Spawn(900.0);
    bed.Pass();
    CHECK((bed.Here(walker) && !bed.There(walker)));
    MoveActor(bed.world, walker, Vec3d(1'050.0, 0.0, 0.0));
    bed.Pass(5);
    CHECK(bed.Here(walker));
    MoveActor(bed.world, walker, Vec3d(1'200.0, 0.0, 0.0));
    bed.Pass();
    CHECK(bed.Here(walker));
    bed.Pass(3);
    CHECK(!bed.Here(walker));
    // 안쪽 경계를 지나야 돌아온다.
    MoveActor(bed.world, walker, Vec3d(1'050.0, 0.0, 0.0));
    bed.Pass(2);
    CHECK(!bed.Here(walker));
    MoveActor(bed.world, walker, Vec3d(950.0, 0.0, 0.0));
    bed.Pass();
    CHECK(bed.Here(walker));

    TeleportActor(bed.world, walker, Vec3d(Away, 0.0, 0.0));
    bed.Pass();
    CHECK((bed.Here(walker) && bed.There(walker)));
    bed.Pass(3);
    CHECK((!bed.Here(walker) && bed.There(walker)));
    // 셋째 축도 센다.
    MoveActor(bed.world, walker, Vec3d(0.0, 0.0, 2'000.0));
    bed.Pass(5);
    CHECK((!bed.Here(walker) && !bed.There(walker)));
    CHECK((bed.logs.errors == 0 && bed.logs.warnings == 0));
}

// 순간이동은 짧아도 전체 판정을 기다리지 않는다. 같은 거리를 걸으면 기다린다.
TEST(NetInterestSource_ShortTeleportsArriveAtOnce) {
    uint32 walksSeen = 0;
    constexpr uint32 Phases = 10; // 전체 판정은 열 패스에 한 번이다
    for (uint32 phase = 0; phase < Phases; ++phase) {
        for (const bool teleports : {false, true}) {
            RangeBed bed;
            bed.Interest().SetSettings({.refineMs = 1'000});
            const ObjectHandle walker = bed.Spawn(1'020.0);
            bed.Pass(Phases + phase);
            REQUIRE(!bed.Here(walker));
            const Vec3d place(990.0, 0.0, 0.0);
            if (teleports) {
                TeleportActor(bed.world, walker, place);
            } else {
                MoveActor(bed.world, walker, place);
            }

            bed.Pass();
            CHECK((!teleports || bed.Here(walker)));
            walksSeen += !teleports && bed.Here(walker) ? 1 : 0;
            bed.Pass(Phases);
            CHECK(bed.Here(walker));
        }
    }

    CHECK(walksSeen == 1);
}

// 탄 것은 함께 오고 함께 간다. 스스로 움직이지 않아도, 앞뒤 어느 쪽을 먼저 복제해도 같다.
TEST(NetInterestSource_PassengersTravelTogether) {
    for (const bool carFirst : {true, false}) {
        RangeBed bed;
        const ObjectHandle car = bed.Spawn(0.0, carFirst);
        const ObjectHandle driver = bed.Spawn(0.0);
        const ObjectHandle hat = bed.Spawn(0.0);
        AttachActor(bed.world, driver, RootOf(bed.world, car));
        AttachActor(bed.world, hat, RootOf(bed.world, driver));
        if (!carFirst) {
            bed.Share(car);
        }

        bed.Pass();
        CHECK((bed.IsWith(driver, car) && bed.IsWith(hat, car) && bed.IsWith(car, car)));
        const uint8 teleports = PlacementOf(bed.server, driver).teleports;
        uint32 crossings = 0;
        bool wasHere = true;
        for (const double x : {500.0, 1'050.0, 1'300.0, 2'000.0, 2'000.0, 2'000.0, 1'300.0, 1'050.0,
                               990.0, 0.0, 5'000.0, 5'000.0, 5'000.0, 5'000.0, 10.0}) {
            MoveActor(bed.world, car, Vec3d(x, 0.0, 0.0));
            bed.Pass();
            const bool isHere = bed.Here(car);
            CHECK((bed.Here(driver) == isHere && bed.Here(hat) == isHere));
            crossings += isHere != wasHere ? 1 : 0;
            wasHere = isHere;
        }

        CHECK((crossings == 4 && wasHere));

        // 차가 순간이동해도 탄 것의 상대 자리는 이어진다.
        TeleportActor(bed.world, car, Vec3d(Away, 0.0, 0.0));
        bed.Pass();
        CHECK((bed.There(car) && bed.There(driver) && bed.There(hat)));
        CHECK(PlacementOf(bed.server, driver).teleports == teleports);

        // 내린 곳에서 잰다. 처음 탄 곳이 아니다.
        DetachActor(bed.world, driver);
        MoveActor(bed.world, car, Vec3d(0.0, 0.0, 0.0));
        bed.Pass(4);
        CHECK((bed.IsWith(driver, driver) && bed.IsWith(hat, driver)));
        CHECK((bed.Here(car) && !bed.There(car)));
        CHECK((!bed.Here(driver) && bed.There(driver) && !bed.Here(hat) && bed.There(hat)));
        CHECK((bed.logs.errors == 0 && bed.logs.warnings == 0));
    }
}

// 복제하지 않는 배와 모두에게 가는 배에 붙은 것은 배가 움직이면 자리가 바뀐다. 값을 보내지 않는
// 것도 자리는 안다.
TEST(NetInterestSource_ShipsCarryTheirCargo) {
    for (const bool follows : {true, false}) {
        for (const bool replicated : {true, false}) {
            for (const bool onDeck : {true, false}) {
                RangeBed bed;
                const ObjectHandle ship = bed.server.Spawn(PlacedType(), replicated);
                const ObjectHandle crate = bed.Spawn(0.0);
                AttachActor(bed.world, crate,
                            onDeck ? ArmOf(bed.world, ship) : RootOf(bed.world, ship));
                REQUIRE(SetFollows(bed.server, crate, follows));
                bed.Pass();
                CHECK((bed.IsWith(crate, crate) && bed.Here(crate) && !bed.There(crate)));
                const NetPlacement before = PlacementOf(bed.server, crate);
                for (const double x : {3'000.0, Away}) {
                    MoveActor(bed.world, ship, Vec3d(x, 0.0, 0.0));
                    bed.Pass(4);
                    CHECK((!bed.Here(crate) && bed.There(crate) == (x == Away)));
                }

                // 붙은 채 가는 것의 배치는 그대로다. 배의 순간이동도 적히지 않는다.
                TeleportActor(bed.world, ship, Vec3d(Away + 10.0, 0.0, 0.0));
                bed.Pass();
                const NetPlacement after = PlacementOf(bed.server, crate);
                CHECK((after.mode == NetPlacementMode::Attached) == (replicated && follows));
                CHECK((after == before) == (after.mode == NetPlacementMode::Attached));
                CHECK(after.teleports == (after.mode == NetPlacementMode::Attached
                                              ? before.teleports
                                              : NetPlacement::NextCount(before.teleports)));

                // 배는 그대로이고 갑판만 움직인다.
                if (onDeck) {
                    MoveComponent(bed.world, ArmOf(bed.world, ship), Vec3d(-Away, 0.0, 0.0));
                    bed.Pass(4);
                    CHECK((bed.Here(crate) && !bed.There(crate)));
                }

                CHECK(bed.logs.errors == 0);
            }
        }
    }
}

// 승강기의 루트는 그대로이고 발판만 움직여도, 발판의 상자와 상자에 붙은 등까지 반경이 따라간다.
TEST(NetInterestSource_LiftsWidenTheReach) {
    RangeBed bed;
    const ObjectHandle lift = bed.Spawn(0.0);
    const ObjectHandle crate = bed.Spawn(0.0);
    const ObjectHandle lamp = bed.Spawn(0.0);
    const ObjectHandle platform = ArmOf(bed.world, lift); // 앞으로 100 cm에 있다
    AttachActor(bed.world, crate, platform);
    AttachActor(bed.world, lamp, RootOf(bed.world, crate));
    MoveActor(bed.world, lamp, Vec3d(50.0, 0.0, 0.0));
    bed.LookFrom(bed.here, 3'500.0);
    bed.Pass();
    const auto reach = [&]() noexcept {
        return bed.Interest().ReachOf(bed.server.Find(lift).Index());
    };
    CHECK((bed.IsWith(crate, lift) && bed.IsWith(lamp, lift) && reach() == Range + 200.0));
    CHECK((!bed.Here(lift) && !bed.Here(crate) && !bed.Here(lamp)));
    MoveComponent(bed.world, platform, Vec3d(3'000.0, 0.0, 0.0));
    bed.Pass();
    CHECK(reach() == Range + 3'100.0);
    CHECK((bed.Here(lift) && bed.Here(crate) && bed.Here(lamp)));
    MoveComponent(bed.world, platform, Vec3d(100.0, 0.0, 0.0));
    bed.Pass(4);
    CHECK(reach() == Range + 200.0);
    CHECK((!bed.Here(lift) && !bed.Here(crate) && !bed.Here(lamp)));

    // 상자가 스스로 움직여도 등까지 다시 잰다.
    MoveActor(bed.world, crate, Vec3d(1'000.0, 0.0, 0.0));
    bed.Pass();
    CHECK(reach() == Range + 1'200.0);
    // 떼면 남은 것만 센다.
    DetachActor(bed.world, crate);
    bed.Pass();
    CHECK((reach() == Range && bed.IsWith(lamp, crate)));
}

// 뿌리나 뿌리의 부모가 커지면 붙은 것이 멀어진다. 붙은 것에는 이동이 적히지 않는다.
TEST(NetInterestSource_ScaledRootsMeasureAgain) {
    RangeBed bed;
    const ObjectHandle dock = bed.Spawn(0.0, false);
    const ObjectHandle ship = bed.Spawn(0.0);
    const ObjectHandle turret = bed.Spawn(0.0);
    const auto resize = [&](ObjectHandle actor, double scale) noexcept {
        CHECK(bed.world.With<SceneComponent>(
            RootOf(bed.world, actor), [scale](SceneComponent& scene) noexcept {
                return scene.SetRelativeScale(Vec3d(scale, scale, scale));
            }));
        bed.Pass();
    };
    const auto reach = [&]() noexcept {
        return bed.Interest().ReachOf(bed.server.Find(ship).Index());
    };
    AttachActor(bed.world, ship, RootOf(bed.world, dock));
    AttachActor(bed.world, turret, RootOf(bed.world, ship));
    MoveActor(bed.world, turret, Vec3d(1'000.0, 0.0, 0.0));
    bed.LookFrom(bed.here, 3'500.0);
    bed.Pass();
    CHECK((reach() == Range + 1'000.0 && !bed.Here(ship) && !bed.Here(turret)));
    resize(ship, 3.0);
    CHECK((reach() == Range + 3'000.0 && bed.Here(ship) && bed.Here(turret)));
    resize(dock, 2.0);
    CHECK(reach() == Range + 6'000.0);
    resize(dock, 1.0);
    CHECK(reach() == Range + 3'000.0);

    // 혼자이던 동안 바뀐 크기에서 다시 붙고, 붙기 앞의 크기로 돌아간다.
    DetachActor(bed.world, turret);
    bed.Pass();
    CHECK(reach() == Range);
    resize(ship, 1.0);
    AttachActor(bed.world, turret, RootOf(bed.world, ship));
    MoveActor(bed.world, turret, Vec3d(1'000.0, 0.0, 0.0));
    bed.Pass();
    CHECK(reach() == Range + 1'000.0);
    resize(ship, 3.0);
    CHECK((reach() == Range + 3'000.0 && bed.logs.errors == 0));
}

// 한 패스에 여러 묶음의 거리를 다시 재도 저마다 자기 뿌리에서 잰다.
TEST(NetInterestSource_GroupsMeasureFromTheirOwnRoots) {
    RangeBed bed;
    constexpr uint32 Count = 4;
    ObjectHandle ships[Count];
    ObjectHandle turrets[Count];
    for (uint32 index = 0; index < Count; ++index) {
        ships[index] = bed.Spawn(10'000.0 * index);
        turrets[index] = bed.Spawn(0.0);
        AttachActor(bed.world, turrets[index], RootOf(bed.world, ships[index]));
    }

    for (const double step : {200.0, 700.0, 100.0}) {
        for (uint32 index = 0; index < Count; ++index) {
            MoveActor(bed.world, turrets[index], Vec3d(step * (index + 1), 0.0, 0.0));
        }

        bed.Pass();
        for (uint32 index = 0; index < Count; ++index) {
            const NetObjectId ship = bed.server.Find(ships[index]);
            CHECK(bed.Interest().ReachOf(ship.Index()) == Range + step * (index + 1));
        }
    }
}

// 부모의 자리를 따르지 않는 것은 부모의 묶음이 아니다. 실행 중에 켜고 끄면, 그때 자리가 그대로여도
// 다시 정한다.
TEST(NetInterestSource_AbsoluteLocationsStandAlone) {
    RangeBed bed;
    const ObjectHandle base = bed.Spawn(0.0);
    const ObjectHandle child = bed.Spawn(0.0);
    const ObjectHandle leaf = bed.Spawn(0.0);
    AttachActor(bed.world, child, RootOf(bed.world, base));
    AttachActor(bed.world, leaf, RootOf(bed.world, child));
    bed.Pass();
    CHECK((bed.IsWith(child, base) && bed.IsWith(leaf, base)));
    for (uint32 round = 0; round < 2; ++round) {
        MoveActor(bed.world, base, Vec3d(0.0, 0.0, 0.0));
        bed.Pass();
        SetAbsolute(bed.world, child, true);
        bed.Pass();
        CHECK((bed.IsWith(child, child) && bed.IsWith(leaf, child)));
        MoveActor(bed.world, base, Vec3d(5'000.0, 0.0, 0.0));
        bed.Pass(4);
        CHECK((!bed.Here(base) && bed.Here(child) && bed.Here(leaf)));
        // 부모가 있는 곳으로 간다.
        SetAbsolute(bed.world, child, false);
        bed.Pass(4);
        CHECK((bed.IsWith(child, base) && bed.IsWith(leaf, base)));
        CHECK((!bed.Here(child) && !bed.Here(leaf)));
    }

    CHECK(bed.logs.errors == 0);
}

// 서로의 component에 붙은 둘은 서로의 뿌리가 되지 않는다.
TEST(NetInterestSource_CrossedActorsHaveOneRoot) {
    for (const bool underRoot : {true, false}) {
        RangeBed bed;
        const ObjectHandle one = bed.Spawn(0.0);
        const ObjectHandle two = bed.Spawn(0.0);
        const ObjectHandle stand = AddLooseComponent(bed.world, one);
        // underRoot면 하나는 둘의 루트 아래에 있다. 아니면 둘 다 최상위 component에 붙는다.
        const ObjectHandle other =
            underRoot ? ArmOf(bed.world, two) : AddLooseComponent(bed.world, two);
        AttachActor(bed.world, one, other);
        AttachActor(bed.world, two, stand);
        bed.Pass();
        CHECK((bed.IsWith(one, underRoot ? two : one) && bed.IsWith(two, two)));
        CHECK((bed.Here(one) && bed.Here(two)));
        // 둘의 자리는 하나가 가진 것에 달려 있다.
        MoveComponent(bed.world, stand, Vec3d(Away, 0.0, 0.0));
        bed.Pass(4);
        CHECK((!bed.Here(two) && bed.There(two)));
        CHECK((bed.Here(one) == !underRoot && bed.There(one) == underRoot));
        if (!underRoot) {
            MoveComponent(bed.world, other, Vec3d(Away, 0.0, 0.0));
            bed.Pass(4);
            CHECK((!bed.Here(one) && bed.There(one)));
        }
    }
}

// 자식을 보다가 부모가 먼저 뿌리가 되면, 그 부모에 붙은 나머지도 새 묶음으로 옮긴다. 어느 쪽이 먼저
// 적혀도 같다.
TEST(NetInterestSource_ParentsFoundOnTheWayTakeAllAlong) {
    for (uint32 order = 0; order < 8; ++order) {
        RangeBed bed;
        const ObjectHandle train = bed.Spawn(0.0);
        const ObjectHandle wagon = bed.Spawn(0.0);
        const ObjectHandle leaf = bed.Spawn(0.0);
        const ObjectHandle quiet = bed.Spawn(0.0);
        const ObjectHandle deep = bed.Spawn(0.0);
        AttachActor(bed.world, wagon, RootOf(bed.world, train));
        AttachActor(bed.world, leaf, RootOf(bed.world, wagon));
        AttachActor(bed.world, quiet, RootOf(bed.world, wagon));
        AttachActor(bed.world, deep, RootOf(bed.world, quiet));
        bed.Pass(2);
        for (const ObjectHandle actor : {wagon, leaf, quiet, deep}) {
            CHECK(bed.IsWith(actor, train));
        }

        // 이미 적혀 있으면 앞의 자리에 남는다.
        if ((order & 1) != 0) {
            MoveActor(bed.world, leaf, Vec3d(1.0, 0.0, 0.0));
        }

        if ((order & 2) != 0) {
            MoveActor(bed.world, deep, Vec3d(1.0, 0.0, 0.0));
        }

        // 부모를 따르지 않게 하는 것은 아래에 붙은 것을 적지 않는다.
        if ((order & 4) != 0) {
            SetAbsolute(bed.world, wagon, true);
        } else {
            DetachActor(bed.world, wagon);
        }

        bed.Pass();
        CHECK(bed.IsWith(train, train));
        for (const ObjectHandle actor : {wagon, leaf, quiet, deep}) {
            CHECK((bed.IsWith(actor, wagon) && bed.Here(actor)));
        }

        MoveActor(bed.world, wagon, Vec3d(Away, 0.0, 0.0));
        bed.Pass(4);
        CHECK((bed.Here(train) && !bed.There(train)));
        for (const ObjectHandle actor : {wagon, leaf, quiet, deep}) {
            CHECK((!bed.Here(actor) && bed.There(actor)));
        }
    }
}

// 뿌리가 어떻게 없어져도 붙어 있던 것은 자기 자리에서 다시 판정받는다.
TEST(NetInterestSource_LostRootsLeaveNoOrphans) {
    enum class End : uint8 {
        NotReplicated,
        Stopped,
        Destroyed,
        Everyone,
        OwnerOnly
    };
    for (const End end :
         {End::NotReplicated, End::Stopped, End::Destroyed, End::Everyone, End::OwnerOnly}) {
        RangeBed bed;
        const ObjectHandle car = bed.Spawn(0.0);
        const ObjectHandle rider = bed.Spawn(0.0);
        const ObjectHandle hat = bed.Spawn(0.0);
        AttachActor(bed.world, rider, RootOf(bed.world, car));
        AttachActor(bed.world, hat, RootOf(bed.world, rider));
        // 탄 동안의 이동은 탄 것에 적히지 않는다.
        MoveActor(bed.world, car, Vec3d(Away, 0.0, 0.0));
        bed.Pass(4);
        MoveActor(bed.world, car, Vec3d(0.0, 0.0, 0.0));
        bed.Pass(4);
        MoveActor(bed.world, car, Vec3d(Away, 0.0, 0.0));
        bed.Pass(4);
        CHECK((bed.IsWith(hat, car) && bed.There(hat) && !bed.Here(hat)));
        if (end == End::NotReplicated) {
            REQUIRE(bed.server.SetReplicated(car, false));
        } else if (end == End::Stopped) {
            REQUIRE(bed.server.Stop(car, true));
        } else if (end == End::Destroyed) {
            REQUIRE(bed.world.DestroyActor(car));
        } else {
            REQUIRE(bed.server.SetFilter(car, end == End::Everyone ? NetFilterKind::Always
                                                                   : NetFilterKind::OwnerOnly));
        }

        bed.Pass(4);
        CHECK((bed.IsWith(rider, rider) && bed.IsWith(hat, rider)));
        CHECK((!bed.Here(rider) && bed.There(rider) && !bed.Here(hat) && bed.There(hat)));
        if (end != End::Destroyed) {
            // 아직 차에 붙어 있다.
            MoveActor(bed.world, car, Vec3d(0.0, 0.0, 0.0));
            bed.Pass(4);
            CHECK((bed.Here(rider) && !bed.There(rider) && bed.Here(hat) && !bed.There(hat)));
        }

        CHECK(bed.logs.errors == 0);
    }
}

// 소유한 것이 하나라도 든 묶음은 멀어도 모두 간다. 소유를 잃으면 지연 뒤에 나간다.
TEST(NetInterestSource_OwnersReceiveFromAfar) {
    RangeBed bed;
    const ObjectHandle controller = bed.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle car = bed.Spawn(5'000.0);
    const ObjectHandle bomb = bed.Spawn(0.0);
    AttachActor(bed.world, bomb, RootOf(bed.world, car));
    bed.server.replication->SyncPlayer(bed.here, controller, {});
    bed.Pass();
    CHECK((!bed.Here(car) && !bed.Here(bomb)));
    REQUIRE(bed.server.SetOwner(bomb, controller));
    bed.Pass();
    CHECK((bed.Here(car) && bed.Here(bomb) && !bed.There(car) && !bed.There(bomb)));
    REQUIRE(bed.server.SetOwner(bomb, {}));
    bed.Pass();
    CHECK((bed.Here(car) && bed.Here(bomb)));
    bed.Pass(3);
    CHECK((!bed.Here(car) && !bed.Here(bomb)));
}

// 한 연결이 소유한 운전자가 탄 차다. 그 연결에는 어디서나 있고, 다른 연결에서는 함께 들고 난다.
TEST(NetInterestSource_OwnedDriversTakeTheCar) {
    RangeBed bed;
    const ObjectHandle controller = bed.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle car = bed.Spawn(0.0);
    const ObjectHandle driver = bed.Spawn(0.0);
    const ObjectHandle rider = bed.Spawn(0.0);
    AttachActor(bed.world, driver, RootOf(bed.world, car));
    AttachActor(bed.world, rider, RootOf(bed.world, car));
    bed.server.replication->SyncPlayer(bed.here, controller, driver);
    REQUIRE(bed.server.SetOwner(driver, controller));
    for (const double x : {0.0, Away, 5'000.0, Away, 0.0}) {
        MoveActor(bed.world, car, Vec3d(x, 0.0, 0.0));
        for (uint32 pass = 0; pass < 4; ++pass) {
            bed.Pass();
            CHECK((bed.Here(car) && bed.Here(driver) && bed.Here(rider)));
            CHECK((bed.There(driver) == bed.There(car) && bed.There(rider) == bed.There(car)));
        }

        CHECK(bed.There(car) == (x == Away));
    }
}

// 쓸 수 없는 반경은 앞의 값이나 기본값이고 타입마다 한 번 알린다. 실행 중에 바꾼 것은 그
// 패스부터다.
TEST(NetInterestSource_RangesMayChange) {
    RangeBed bed;
    const ObjectHandle actor = bed.Spawn(2'000.0);
    bed.Pass();
    CHECK(!bed.Here(actor));
    const auto reach = [&](ObjectHandle which) noexcept {
        return bed.Interest().ReachOf(bed.server.Find(which).Index());
    };
    bed.SetRange(actor, 3'000.0f);
    bed.Pass();
    CHECK((bed.Here(actor) && reach(actor) == 3'000.0));
    CHECK(bed.logs.errors == 0);
    for (const float bad : {0.0f, -1.0f, platform::PlatformMath::Infinity<float>(),
                            platform::PlatformMath::QuietNaN<float>()}) {
        bed.SetRange(actor, bad);
        bed.Pass(4);
        CHECK((bed.Here(actor) && reach(actor) == 3'000.0 && bed.logs.errors == 1));
    }

    // 처음부터 나쁘면 기본값이다.
    const ObjectHandle late = bed.Spawn(2'000.0, false);
    bed.Share(late, -5.0f);
    bed.Pass();
    CHECK((bed.Here(late) && reach(late) == 15'000.0 && bed.logs.errors == 1));
    bed.SetRange(actor, 1'000.0f);
    bed.Pass(4);
    CHECK((!bed.Here(actor) && reach(actor) == 1'000.0));
    bed.SetRange(late, 1'500.0f);
    bed.Pass(4);
    CHECK((!bed.Here(late) && reach(late) == 1'500.0));
}

// 주기와 몫도 설정에서 온다. 쓸 수 없는 priority는 앞의 값이나 기본값이고 타입마다 한 번 알린다.
TEST(NetInterestSource_SchedulesMayChange) {
    RangeBed bed;
    const auto write = [&](ObjectHandle actor, StringView field, const FieldValue& value) noexcept {
        auto type = bed.world.Objects().AcquireType(bed.world.Access(), actor);
        PropertyPathBuffer path;
        CHECK((type && ParsePropertyPath(type.Value(), field, path)));
        CHECK(PathWrite(bed.world.Objects(), bed.world.Access(), actor, path.View(), value));
    };
    const auto set = [&](ObjectHandle actor, float priority, uint8 interval, bool uses) noexcept {
        FieldValue value(NetAllocator());
        value.kind = ValueKind::Float32;
        value.float32 = priority;
        write(actor, "replication.priority", value);
        value.kind = ValueKind::UInt8;
        value.unsignedInteger = interval;
        write(actor, "replication.minInterval", value);
        value.kind = ValueKind::Bool;
        value.boolean = uses;
        write(actor, "replication.distanceInterval", value);
    };
    const auto has = [&](ObjectHandle actor, float priority, uint8 interval, bool uses) noexcept {
        const NetObjectSchedule now = bed.server.Server().ScheduleOf(bed.server.Find(actor));
        return now.priority == priority && now.minInterval == interval && now.usesDistance == uses;
    };
    const ObjectHandle actor = bed.Spawn(0.0);
    bed.Pass();
    CHECK(has(actor, 1.0f, 1, true));
    set(actor, 3.0f, 4, false);
    bed.Pass();
    CHECK((has(actor, 3.0f, 4, false) && bed.logs.errors == 0));
    for (const float bad : {0.0f, -1.0f, platform::PlatformMath::Infinity<float>(),
                            platform::PlatformMath::QuietNaN<float>()}) {
        set(actor, bad, 0, true);
        bed.Pass();
        // 나머지는 새 값이고 0은 1과 같다.
        CHECK((has(actor, 3.0f, 1, true) && bed.logs.errors == 1));
    }

    const ObjectHandle late = bed.Spawn(0.0, false);
    set(late, -5.0f, 2, false);
    bed.Share(late);
    bed.Pass();
    CHECK((has(late, 1.0f, 2, false) && bed.logs.errors == 1));
}

// 루트가 없으면 모두에게 가고 타입마다 한 번 알린다. 루트가 생기면 그 자리에서 재고, 잃으면
// 마지막 자리에 있는 것으로 본다.
TEST(NetInterestSource_RootlessActorsGoEverywhere) {
    RangeBed bed;
    bed.logs.expectedText = "has no place";
    const ObjectHandle manager = bed.Spawn(0.0, true, ObjectTypeIdOf<Actor>());
    const ObjectHandle second = bed.Spawn(0.0, true, ObjectTypeIdOf<Actor>());
    bed.Pass(3);
    for (const ObjectHandle actor : {manager, second}) {
        CHECK((bed.Here(actor) && bed.There(actor)));
    }

    CHECK(bed.logs.expected == 1);
    const ObjectHandle root = AddLooseComponent(bed.world, manager);
    REQUIRE(bed.world.With<Actor>(
        manager, [root](Actor& actor) noexcept { return actor.SetRootComponent(root); }));
    bed.Pass(4);
    CHECK((bed.Here(manager) && !bed.There(manager)));
    MoveActor(bed.world, manager, Vec3d(Away, 0.0, 0.0));
    bed.Pass(4);
    CHECK((!bed.Here(manager) && bed.There(manager)));
    REQUIRE(bed.world.With<Actor>(
        manager, [](Actor& actor) noexcept { return actor.SetRootComponent({}); }));
    bed.Pass(4);
    CHECK((!bed.Here(manager) && bed.There(manager)));
    CHECK((bed.logs.expected == 1 && bed.logs.warnings == 0 && bed.logs.errors == 0));
}

// 묶음에 든 것은 자기 자리가 없어도 뿌리를 따르므로 모두에게 가지 않는다. 그 경고도 없다.
TEST(NetInterestSource_LostMembersFollowTheirRoot) {
    RangeBed bed;
    bed.logs.expectedText = "has no place";
    const ObjectHandle ship = bed.Spawn(0.0);
    const ObjectHandle cargo = bed.Spawn(0.0, false);
    AttachActor(bed.world, cargo, RootOf(bed.world, ship));
    CHECK(
        bed.world.With<SceneComponent>(RootOf(bed.world, ship), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeScale(Vec3d(1.0e200, 1.0, 1.0));
        }));
    MoveActor(bed.world, cargo, Vec3d(1.0e200, 0.0, 0.0));
    bed.Share(cargo);
    bed.Pass(4);
    CHECK((bed.IsWith(cargo, ship) && bed.Here(cargo) && !bed.There(cargo)));
    CHECK(bed.logs.expected == 0);
}

// 모두에게 보내는 동안 움직인 것은 거리로 거르기 시작할 때 지금 자리에서 잰다.
TEST(NetInterestSource_FiltersReturnToTheNewPlace) {
    RangeBed bed;
    const ObjectHandle walker = bed.Spawn(0.0);
    bed.Pass(4);
    REQUIRE((bed.Here(walker) && !bed.There(walker)));
    REQUIRE(bed.server.SetFilter(walker, NetFilterKind::Always));
    bed.Pass(2);
    MoveActor(bed.world, walker, Vec3d(Away, 0.0, 0.0));
    bed.Pass(2);
    REQUIRE((bed.Here(walker) && bed.There(walker)));
    REQUIRE(bed.server.SetFilter(walker, NetFilterKind::Spatial));
    bed.Pass(4);
    CHECK((!bed.Here(walker) && bed.There(walker)));
}

// 셀 수 없는 자리로 가면 앞의 자리에서 잰다. 처음부터 그러면 모두에게 간다.
TEST(NetInterestSource_PlacesMustBeFinite) {
    RangeBed bed;
    const ObjectHandle hidden = bed.Spawn(0.0, false);
    const ObjectHandle actor = bed.Spawn(0.0);
    AttachActor(bed.world, actor, RootOf(bed.world, hidden));
    MoveActor(bed.world, actor, Vec3d(10.0, 0.0, 0.0));
    bed.Pass();
    CHECK((bed.Here(actor) && !bed.There(actor) && bed.logs.errors == 0));
    MoveActor(bed.world, actor, Vec3d(1.0e200, 0.0, 0.0));
    bed.Pass(4);
    CHECK(!bed.Here(actor));
    const auto stretch = [&](double scale) noexcept {
        CHECK(bed.world.With<SceneComponent>(
            RootOf(bed.world, hidden), [scale](SceneComponent& scene) noexcept {
                return scene.SetRelativeScale(Vec3d(scale, 1.0, 1.0));
            }));
    };
    MoveActor(bed.world, actor, Vec3d(10.0, 0.0, 0.0));
    bed.Pass();
    REQUIRE(bed.Here(actor));
    bed.logs.errors = 0;
    stretch(1.0e200);
    MoveActor(bed.world, actor, Vec3d(1.0e200, 0.0, 0.0));
    bed.Pass(4);
    // 배치와 거리가 하나씩 알린다.
    CHECK((bed.Here(actor) && !bed.There(actor) && bed.logs.errors == 2));

    const ObjectHandle late = bed.Spawn(0.0, false);
    AttachActor(bed.world, late, RootOf(bed.world, hidden));
    MoveActor(bed.world, late, Vec3d(1.0e200, 0.0, 0.0));
    bed.Share(late);
    bed.Pass();
    CHECK((bed.Here(late) && bed.There(late)));
    stretch(1.0);
    MoveActor(bed.world, late, Vec3d(Away, 0.0, 0.0));
    MoveActor(bed.world, actor, Vec3d(Away, 0.0, 0.0));
    bed.Pass(4);
    CHECK((!bed.Here(late) && bed.There(late) && !bed.Here(actor) && bed.There(actor)));
}

// 뿌리의 자리를 셀 수 없는 동안 구성원의 거리는 앞의 것이고, 돌아오면 그사이의 이동까지 잰다.
TEST(NetInterestSource_LostPlacesKeepTheReach) {
    RangeBed bed;
    const ObjectHandle dock = bed.Spawn(0.0, false);
    const ObjectHandle ship = bed.Spawn(0.0);
    const ObjectHandle turret = bed.Spawn(0.0);
    AttachActor(bed.world, ship, RootOf(bed.world, dock));
    AttachActor(bed.world, turret, RootOf(bed.world, ship));
    MoveActor(bed.world, turret, Vec3d(1'000.0, 0.0, 0.0));
    bed.Pass();
    const auto reach = [&]() noexcept {
        return bed.Interest().ReachOf(bed.server.Find(ship).Index());
    };
    REQUIRE(reach() == Range + 1'000.0);
    MoveActor(bed.world, dock, Vec3d(1.5e308, 0.0, 0.0));
    MoveActor(bed.world, ship, Vec3d(1.5e308, 0.0, 0.0)); // 더하면 넘친다
    MoveActor(bed.world, turret, Vec3d(2'000.0, 0.0, 0.0));
    bed.Pass(4);
    CHECK((reach() == Range + 1'000.0 && bed.Here(ship) && bed.Here(turret)));
    MoveActor(bed.world, ship, Vec3d(0.0, 0.0, 0.0));
    MoveActor(bed.world, dock, Vec3d(0.0, 0.0, 0.0));
    bed.Pass();
    CHECK(reach() == Range + 2'000.0);
    // 구성원이 셀 수 없는 자리로 가면 앞의 자리와 거리를 두고 한 번 알린다.
    const uint32 member = bed.server.Find(turret).Index();
    const Vec3d last = bed.Interest().PlaceOf(member);
    CHECK(
        bed.world.With<SceneComponent>(RootOf(bed.world, dock), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeScale(Vec3d(1.0e200, 1.0, 1.0));
        }));
    bed.logs.errors = 0;
    MoveActor(bed.world, turret, Vec3d(1.0e200, 0.0, 0.0));
    bed.Pass(4);
    CHECK((reach() == Range + 2'000.0 && bed.Interest().PlaceOf(member) == last));
    CHECK((bed.IsWith(turret, ship) && bed.logs.errors == 0));
}

// 구성원의 자리를 읽다가 게임이 뒤 차례의 구성원의 루트를 바꾸거나 없앤다. 뒤의 것은 바뀐 루트의
// 자리에 있다.
TEST(NetInterestSource_SocketsMayChangeLaterMembers) {
    for (const bool atOnce : {true, false}) {
        for (const bool destroys : {false, true}) {
            RangeBed bed;
            bed.server.replication->SetReadsAtOnce(atOnce);
            World& world = bed.world;
            const ObjectHandle ship = bed.Spawn(0.0);
            const ObjectHandle riders[] = {bed.Spawn(0.0), bed.Spawn(0.0)};
            const ObjectHandle seats[] = {MountOf(world, ship), ArmOf(world, ship)};
            for (const uint32 index : {0u, 1u}) {
                AttachActor(world, riders[index], seats[index], "Grip");
            }

            bed.Pass(2);
            struct Change {
                World& world;
                const NetInterestSource& source;
                const ObjectHandle (&riders)[2];
                const ObjectHandle (&seats)[2];
                bool destroys;
                uint64 read = 0;
                ObjectHandle changed{};
            } change{.world = world,
                     .source = bed.server.replication->InterestSource(),
                     .riders = riders,
                     .seats = seats,
                     .destroys = destroys,
                     .read = bed.server.replication->InterestSource().MembersRead()};
            for (const ObjectHandle rider : riders) {
                MoveActor(world, rider, Vec3d(100.0, 0.0, 0.0));
            }

            PlacedArm::SetSocketHook(
                [](const PlacedArm& arm, void* user) noexcept {
                    auto& change = *static_cast<Change*>(user);
                    // 구성원 가운데 먼저 읽는 것의 자리를 묻는 때다. 나머지 하나를 바꾼다.
                    if (!change.changed.IsNull() ||
                        change.source.MembersRead() != change.read + 1) {
                        return;
                    }

                    change.changed = change.riders[arm.Handle() == change.seats[0] ? 1 : 0];
                    if (change.destroys) {
                        CHECK(change.world.DestroyActor(change.changed));
                        return;
                    }

                    const ObjectHandle root = MountOf(change.world, change.changed);
                    CHECK(change.world.With<Actor>(change.changed, [root](Actor& actor) noexcept {
                        return actor.SetRootComponent(root);
                    }));
                },
                &change);
            bed.Pass();
            PlacedArm::SetSocketHook(nullptr, nullptr);
            REQUIRE(!change.changed.IsNull());
            if (!destroys) {
                CHECK(bed.Interest().PlaceOf(bed.server.Find(change.changed).Index()) ==
                      LocationOf(world, change.changed));
            }

            bed.Pass(2);
            CHECK(bed.logs.errors == 0);
        }
    }
}

// 구성원만 셀 수 없는 자리로 가도 알린다. 여러 패스 머물러도 한 번이다.
TEST(NetInterestSource_LostMembersAreTold) {
    for (const bool atOnce : {true, false}) {
        RangeBed bed;
        bed.server.replication->SetReadsAtOnce(atOnce);
        const ObjectHandle dock = bed.Spawn(0.0, false);
        const ObjectHandle ship = bed.Spawn(0.0);
        const ObjectHandle turret = bed.Spawn(0.0);
        AttachActor(bed.world, ship, RootOf(bed.world, dock));
        AttachActor(bed.world, turret, RootOf(bed.world, ship));
        MoveActor(bed.world, turret, Vec3d(100.0, 0.0, 0.0));
        CHECK(bed.world.With<SceneComponent>(
            RootOf(bed.world, dock), [](SceneComponent& scene) noexcept {
                return scene.SetRelativeScale(Vec3d(1.0e200, 1.0, 1.0));
            }));
        bed.Pass(2);
        const Vec3d last = bed.Interest().PlaceOf(bed.server.Find(turret).Index());
        CHECK((last.IsFinite() && bed.logs.errors == 0));
        MoveActor(bed.world, turret, Vec3d(1.0e200, 0.0, 0.0)); // 곱하면 넘친다
        bed.Pass(4);
        CHECK(bed.Interest().PlaceOf(bed.server.Find(turret).Index()) == last);
        CHECK((bed.IsWith(turret, ship) && bed.logs.errors == 1));
    }
}

// 묶음의 거리를 다시 잴 때 구성원의 자리를 하나에 한 번만 읽는다. 함께 빌리는 수를 넘거나 묶음이
// 여럿이어도 저마다의 뿌리에서 잰다.
TEST(NetInterestSource_MembersAreReadOnce) {
    constexpr uint32 Count = 90;
    for (const bool atOnce : {true, false}) {
        RangeBed bed;
        bed.server.replication->SetReadsAtOnce(atOnce);
        const NetInterestSource& source = bed.server.replication->InterestSource();
        const ObjectHandle ships[] = {bed.Spawn(0.0), bed.Spawn(10'000.0), bed.Spawn(20'000.0)};
        Array<ObjectHandle> riders(bed.server.allocator);
        const auto shipOf = [](uint32 index) noexcept {
            return index < 70 ? 0U : index < 75 ? 1U : 2U;
        };
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(riders.TryPushBack(bed.Spawn(0.0)));
            AttachActor(bed.world, riders[index], RootOf(bed.world, ships[shipOf(index)]));
        }

        bed.Pass(2);
        uint64 seen = source.MembersRead();
        const auto read = [&]() noexcept {
            bed.Pass();
            const uint64 since = source.MembersRead() - seen;
            seen = source.MembersRead();
            return since;
        };
        CHECK(read() == 0);
        for (uint32 index = 0; index < Count; ++index) {
            MoveActor(bed.world, riders[index], Vec3d(10.0 * index, 0.0, 0.0));
        }

        CHECK(read() == Count);
        for (uint32 index = 0; index < Count; ++index) {
            CHECK(bed.Interest().PlaceOf(bed.server.Find(riders[index]).Index()) ==
                  Vec3d(10'000.0 * shipOf(index) + 10.0 * index, 0.0, 0.0));
        }

        // 100 cm로 올린다.
        const auto reach = [&](uint32 ship) noexcept {
            return bed.Interest().ReachOf(bed.server.Find(ships[ship]).Index());
        };
        CHECK(
            (reach(0) == Range + 700.0 && reach(1) == Range + 800.0 && reach(2) == Range + 900.0));
        // 하나가 움직이면 그 묶음만 모두 잰다.
        MoveActor(bed.world, riders[72], Vec3d(2'000.0, 0.0, 0.0));
        CHECK((read() == 5 && reach(1) == Range + 2'000.0 && read() == 0));
        // 뿌리만 움직이면 거리는 그대로다.
        MoveActor(bed.world, ships[0], Vec3d(500.0, 0.0, 0.0));
        CHECK((read() == 0 && reach(0) == Range + 700.0));
    }
}

// 자리를 쓰는 동안 게임이 뿌리의 루트를 비울 수 있다. 그 패스에 구성원의 거리는 앞의 것이고 자리는
// 지금 것이다. 다음 패스에는 스스로 뿌리다.
TEST(NetInterestSource_MembersOutliveTheirRoot) {
    for (const bool atOnce : {true, false}) {
        RangeBed bed;
        bed.server.replication->SetReadsAtOnce(atOnce);
        const ObjectHandle ship = bed.Spawn(0.0);
        const ObjectHandle rider = bed.Spawn(0.0);
        AttachActor(bed.world, rider, RootOf(bed.world, ship));
        MoveActor(bed.world, rider, Vec3d(300.0, 0.0, 0.0));
        bed.Pass(2);
        const auto reach = [&](ObjectHandle actor) noexcept {
            return bed.Interest().ReachOf(bed.server.Find(actor).Index());
        };
        const auto place = [&]() noexcept {
            return bed.Interest().PlaceOf(bed.server.Find(rider).Index());
        };
        REQUIRE((bed.IsWith(rider, ship) && reach(ship) == Range + 300.0));
        struct Change {
            World& world;
            ObjectHandle ship;
            ObjectHandle rider;
        } change{.world = bed.world, .ship = ship, .rider = rider};
        PlacedActor::SetVelocityHook(
            [](const PlacedActor& actor, void* user) noexcept {
                auto& change = *static_cast<Change*>(user);
                if (actor.Handle() == change.rider) {
                    CHECK(change.world.With<Actor>(change.ship, [](Actor& value) noexcept {
                        return value.SetRootComponent({});
                    }));
                }
            },
            &change);
        MoveActor(bed.world, rider, Vec3d(700.0, 0.0, 0.0));
        bed.Pass();
        PlacedActor::SetVelocityHook(nullptr, nullptr);
        CHECK((bed.IsWith(rider, ship) && reach(ship) == Range + 300.0));
        CHECK(place() == Vec3d(700.0, 0.0, 0.0));
        bed.Pass();
        CHECK((bed.IsWith(rider, rider) && reach(rider) == Range));
        CHECK(place() == Vec3d(700.0, 0.0, 0.0));
    }
}

// 필터를 바꾸어도 묶음과 자리가 맞는다. 옆에 있는 연결에서는 없어지지 않는다.
TEST(NetInterestSource_FiltersMayChange) {
    RangeBed bed;
    const ObjectHandle car = bed.Spawn(0.0);
    const ObjectHandle flag = bed.Spawn(0.0);
    REQUIRE(bed.server.SetFilter(flag, NetFilterKind::Always));
    AttachActor(bed.world, flag, RootOf(bed.world, car));
    bed.Pass(4);
    CHECK((bed.Here(car) && !bed.There(car) && bed.Here(flag) && bed.There(flag)));
    CHECK(PlacementOf(bed.server, flag).mode == NetPlacementMode::World);
    const NetObjectId id = bed.server.Find(flag);
    REQUIRE(bed.server.SetFilter(flag, NetFilterKind::Spatial));
    bed.Pass();
    CHECK((bed.IsWith(flag, car) && bed.Here(flag) && !bed.There(car)));
    CHECK(PlacementOf(bed.server, flag).mode == NetPlacementMode::Attached);
    bed.Pass(3);
    CHECK((bed.Here(flag) && !bed.There(flag) && bed.server.Find(flag) == id));
    // 차가 모두에게 가면 깃발은 스스로 재고, 붙은 채로 간다.
    REQUIRE(bed.server.SetFilter(car, NetFilterKind::Always));
    bed.Pass();
    CHECK((bed.IsWith(flag, flag) && bed.There(car) && !bed.There(flag)));
    CHECK(PlacementOf(bed.server, flag).mode == NetPlacementMode::Attached);
    MoveActor(bed.world, car, Vec3d(Away, 0.0, 0.0));
    bed.Pass(4);
    CHECK((bed.Here(car) && bed.There(car) && !bed.Here(flag) && bed.There(flag)));
}

// 이동과 순간이동을 꺼내거나 쓰다 메모리가 없어도 다음 패스가 잇는다. 하나도 잃지 않고, 하지 않은
// 순간이동을 적지도 않는다.
TEST(NetInterestSource_FailedAllocationsAreRetried) {
    uint32 failures = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 2'000);
        RangeBed bed;
        const ObjectHandle ship = bed.server.Spawn(PlacedType(), false);
        const ObjectHandle train = bed.server.Spawn(PlacedType(), true);
        const ObjectHandle cargo = bed.Spawn(0.0); // World로 간다
        const ObjectHandle rider = bed.Spawn(0.0); // 붙은 채로 간다
        const ObjectHandle hat = bed.Spawn(0.0);
        const ObjectHandle walker = bed.Spawn(0.0);
        AttachActor(bed.world, cargo, RootOf(bed.world, ship));
        AttachActor(bed.world, rider, RootOf(bed.world, train));
        // 한 패스에 옮긴 것이 앞보다 많아야 적을 자리를 늘린다. 조금씩 등록해 미리 늘지 않게 한다.
        ObjectHandle crowd[60];
        for (uint32 index = 0; index < 60; ++index) {
            crowd[index] = bed.Spawn(0.0);
            if (index % 10 == 9) {
                bed.Pass();
            }
        }

        bed.Pass(2);
        const auto teleportsOf = [&](ObjectHandle actor) noexcept {
            return PlacementOf(bed.server, actor).teleports;
        };
        const uint8 cargoBefore = teleportsOf(cargo);
        const uint8 riderBefore = teleportsOf(rider);
        const uint8 walkerBefore = teleportsOf(walker);

        bed.server.failing.FailOnAttempt(attempt);
        for (const ObjectHandle carrier : {ship, train}) {
            TeleportActor(bed.world, carrier, Vec3d(Away, 0.0, 0.0));
        }

        MoveActor(bed.world, rider, Vec3d(3.0, 0.0, 0.0));
        MoveActor(bed.world, walker, Vec3d(7.0, 0.0, 0.0));
        AttachActor(bed.world, hat, RootOf(bed.world, rider));
        for (const ObjectHandle actor : crowd) {
            MoveActor(bed.world, actor, Vec3d(5'000.0, 0.0, 0.0));
        }

        bed.Pass();
        reached = bed.server.failing.Attempts() >= attempt;
        failures += reached ? 1 : 0;
        bed.server.failing.DisableFailure();
        bed.Pass(4);
        CHECK((!bed.Here(cargo) && bed.There(cargo)));
        CHECK((!bed.Here(rider) && bed.There(rider) && bed.IsWith(hat, rider)));
        CHECK((!bed.Here(hat) && bed.There(hat) && bed.Here(walker)));
        CHECK(teleportsOf(cargo) == NetPlacement::NextCount(cargoBefore));
        CHECK((teleportsOf(rider) == riderBefore && teleportsOf(walker) == walkerBefore));
        CHECK(PlacementOf(bed.server, rider).location == Vec3d(3.0, 0.0, 0.0));
        CHECK(PlacementOf(bed.server, hat).mode == NetPlacementMode::Attached);
        for (const ObjectHandle actor : crowd) {
            CHECK(!bed.Here(actor));
        }
    }

    CHECK(failures > 0);
}

// 끝내는 프레임의 순간이동도 마지막 배치에 든다. 붙은 것에는 부모의 순간이동이 들지 않는다.
TEST(NetInterestSource_LastPlacesKnowTheirTeleports) {
    for (const bool attached : {true, false}) {
        for (const bool own : {true, false}) {
            RangeBed bed;
            const ObjectHandle ship = bed.server.Spawn(PlacedType(), attached);
            const ObjectHandle cargo = bed.Spawn(0.0);
            AttachActor(bed.world, cargo, RootOf(bed.world, ship));
            bed.Pass(2);
            CHECK((PlacementOf(bed.server, cargo).mode == NetPlacementMode::Attached) == attached);
            const ObjectHandle transform =
                bed.server.Server().Parts(bed.server.Find(cargo))[1].object;
            const auto teleports = [&]() noexcept {
                auto read =
                    bed.world.With<NetTransform>(transform, [](NetTransform& value) noexcept {
                        return value.Placement().teleports;
                    });
                CHECK(read);
                return read ? read.Value() : uint8{0};
            };
            const uint8 before = teleports();
            TeleportActor(bed.world, own ? cargo : ship, Vec3d(30.0, 0.0, 0.0));
            REQUIRE(bed.server.Stop(cargo, true));
            const bool counts = own || !attached;
            CHECK(teleports() == (counts ? NetPlacement::NextCount(before) : before));
        }
    }
}

} // namespace rocks::net::test::net_interest_source_tests_file
