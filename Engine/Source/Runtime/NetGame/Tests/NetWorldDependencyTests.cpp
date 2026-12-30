#include "NetPrefabCompanionTestSupport.h"
#include "NetWorldFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetServerReplication.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 게임이 정한 의존의 시험이다(Docs/Design/GameNetworking 7.28절). 원본을 받는 연결은 멀리 있는
// 대상도 받는다.
namespace rocks::net::test::net_world_dependency_tests_file {

using Rule = GameRule::Rule;

namespace {

// 두 연결 어느 쪽에서도 먼 자리다.
constexpr double Nowhere = 50'000.0;

struct DependRange : FilterRange {
    Result<void> Link(ObjectHandle source, ObjectHandle target) noexcept {
        return server.replication->AddDependency(source, target);
    }

    void Unlink(ObjectHandle source, ObjectHandle target) noexcept {
        server.replication->RemoveDependency(source, target);
    }

    // 원점의 Spatial 원본이다. here만 받는다.
    ObjectHandle Source() noexcept {
        return Spawn(0.0);
    }

    ObjectHandle Target() noexcept {
        return Spawn(Nowhere);
    }

    usize Count() noexcept {
        return server.replication->DependencyCount();
    }
};

} // namespace

// 원본이 어떤 필터든 그것을 받는 연결에 대상이 간다. 대상의 필터가 막는 것은 넘지 못한다.
TEST(NetWorldDependency_FollowsTheSource) {
    constexpr NetFilterKind Kinds[] = {NetFilterKind::Always, NetFilterKind::Spatial,
                                       NetFilterKind::OwnerOnly, NetFilterKind::Custom};
    for (const NetFilterKind from : Kinds) {
        for (const NetFilterKind to : Kinds) {
            DependRange bed;
            const GameRule nearby(Rule::Near);
            const GameRule closed(Rule::Open);
            bed.Add("Near", nearby);
            bed.Add("Closed", closed);
            const ObjectHandle controller = bed.server.Spawn(ObjectTypeIdOf<Actor>(), false);
            bed.server.replication->SyncPlayer(bed.here, controller, {});
            const ObjectHandle source = bed.Source();
            const ObjectHandle target = bed.Target();
            if (from == NetFilterKind::OwnerOnly) {
                REQUIRE(bed.server.SetOwner(source, controller));
            }

            REQUIRE(SetActorFilter(bed.world, source, from,
                                   from == NetFilterKind::Custom ? bed.Named("Near") : Name{}));
            REQUIRE(SetActorFilter(bed.world, target, to,
                                   to == NetFilterKind::Custom ? bed.Named("Closed") : Name{}));
            bed.Pass(2);
            const bool isOpen = to == NetFilterKind::Always;
            const bool isBrought = to == NetFilterKind::Spatial;
            CHECK(bed.Reach(target, isOpen, isOpen));
            REQUIRE(bed.Link(source, target));
            bed.Pass();
            const bool both = from == NetFilterKind::Always;
            CHECK(bed.Reach(source, true, both));
            CHECK(bed.Reach(target, isOpen || isBrought, isOpen || (isBrought && both)));
            // 반대로는 끌어오지 않는다.
            MoveActor(bed.world, target, Vec3d(Away, 0.0, 0.0));
            bed.Pass(4);
            CHECK(bed.Reach(source, true, both));
            CHECK(bed.Reach(target, isOpen || isBrought, isOpen || isBrought));
            bed.Unlink(source, target);
            bed.Pass(4);
            CHECK(bed.Reach(target, isOpen, isOpen || isBrought));
            CHECK((bed.Count() == 0 && bed.logs.warnings == 0 && bed.logs.errors == 0));
        }
    }
}

// 부르는 규칙이다. 실패하면 아무것도 남지 않는다.
TEST(NetWorldDependency_ArgumentsAreChecked) {
    DependRange bed;
    const ObjectHandle source = bed.Source();
    const ObjectHandle target = bed.Target();
    CHECK(bed.Link(source, source).Error() == ErrorCode::InvalidArgument);
    CHECK(bed.Link({}, target).Error() == ErrorCode::NotFound);
    CHECK(bed.Link(source, {}).Error() == ErrorCode::NotFound);
    CHECK(bed.Link({}, {}).Error() == ErrorCode::NotFound);
    const ObjectHandle doomed = bed.Target();
    REQUIRE(bed.world.DestroyActor(doomed));
    CHECK(bed.Link(source, doomed).Error() == ErrorCode::NotFound);
    CHECK(bed.Link(doomed, target).Error() == ErrorCode::NotFound);
    CHECK(bed.Count() == 0);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE((bed.Link(source, target) && bed.Link(target, source)));
        CHECK(bed.Count() == 2); // 이미 있으면 그대로다
    }

    bed.Unlink(source, doomed);
    bed.Unlink({}, {});
    CHECK(bed.Count() == 2);
    bed.Unlink(source, target);
    bed.Unlink(source, target);
    CHECK(bed.Count() == 1);
    bed.Unlink(target, source);
    CHECK(bed.Count() == 0);

    // 열일곱째다. 등록하지 않은 대상도 센다.
    ObjectHandle many[NetMaxInterestTargets];
    for (uint32 index = 0; index < NetMaxInterestTargets; ++index) {
        many[index] = bed.Spawn(Nowhere, index % 2 == 0);
        REQUIRE(bed.Link(source, many[index]));
    }

    CHECK(bed.Link(source, target).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(bed.Link(source, many[3]));
    // 대상 하나를 가리키는 원본의 수에는 상한이 없다.
    for (const ObjectHandle other : many) {
        REQUIRE(bed.Link(other, target));
    }

    CHECK(bed.Count() == 2 * NetMaxInterestTargets);
    bed.Pass();
    // 파괴를 요청한 것은 끝났다는 알림이 오기 전에도 자리를 내준다.
    REQUIRE(bed.world.DestroyActor(many[0]));
    REQUIRE(bed.Link(source, target));
    bed.Pass(2);
    CHECK((bed.Here(target) && bed.Here(many[2]) && !bed.There(target)));
    CHECK(bed.Count() == 2 * NetMaxInterestTargets - 1);
}

// 어느 쪽을 먼저 등록하든, 뒤에 등록하든, 껐다 켜든 등록한 프레임에 함께 간다.
TEST(NetWorldDependency_WaitsForBothSides) {
    for (const bool sourceFirst : {true, false}) {
        DependRange bed;
        const ObjectHandle source = bed.Spawn(0.0, false);
        const ObjectHandle target = bed.Spawn(Nowhere, false);
        REQUIRE(bed.Link(source, target));
        const ObjectHandle order[] = {sourceFirst ? source : target, sourceFirst ? target : source};
        bed.Share(order[0]);
        bed.Pass();
        CHECK((bed.Here(source) == sourceFirst && !bed.Here(target)));
        bed.Share(order[1]);
        bed.Pass();
        CHECK((bed.Reach(source, true, false) && bed.Reach(target, true, false)));
        for (const ObjectHandle toggled : {source, target}) {
            const NetObjectId before = bed.server.Find(toggled);
            REQUIRE(bed.server.SetReplicated(toggled, false));
            bed.Pass(4);
            CHECK(bed.Here(target) == false);
            REQUIRE(bed.server.SetReplicated(toggled, true));
            bed.Pass();
            CHECK((bed.Reach(source, true, false) && bed.Reach(target, true, false)));
            // 한 프레임에 껐다 켜면 번호만 바뀐다.
            REQUIRE(bed.server.SetReplicated(toggled, false));
            REQUIRE(bed.server.SetReplicated(toggled, true));
            bed.Pass();
            CHECK((bed.Here(target) && !(bed.server.Find(toggled) == before)));
        }

        // 등록하지 않은 동안 풀면 다시 이어지지 않는다.
        REQUIRE(bed.server.SetReplicated(target, false));
        bed.Unlink(source, target);
        REQUIRE(bed.server.SetReplicated(target, true));
        bed.Pass(2);
        CHECK((bed.Here(source) && !bed.Here(target)));
    }
}

// 끝난 Actor의 것은 모두 없어진다. 시작하기 전에 없어진 것은 알림이 없으므로 자리가 모자랄 때
// 지운다.
TEST(NetWorldDependency_EndsWithTheActors) {
    DependRange bed;
    const ObjectHandle source = bed.Source();
    const ObjectHandle kept = bed.Target();
    REQUIRE(bed.Link(source, kept));
    for (uint32 round = 0; round < 2; ++round) {
        for (uint32 index = 1; index < NetMaxInterestTargets; ++index) {
            const ObjectHandle never = bed.server.SpawnDeferred(PlacedType(), false);
            REQUIRE((bed.Link(source, never) && bed.Link(never, source)));
            REQUIRE(bed.world.DestroyActor(never));
        }

        bed.Pass();
    }

    // 자리를 내려고 지우는 것은 source의 것뿐이다. 없어진 것이 원본인 것은 두 바퀴의 것이 남는다.
    REQUIRE(bed.Link(source, bed.Target()));
    CHECK(bed.Count() == 2 + 2 * (NetMaxInterestTargets - 1));

    // 자리가 넉넉해도 없어진 것이 끝없이 쌓이지 않는다.
    for (uint32 round = 0; round < 500; ++round) {
        const ObjectHandle never = bed.server.SpawnDeferred(PlacedType(), false);
        REQUIRE(bed.Link(never, kept));
        REQUIRE(bed.world.DestroyActor(never));
        bed.Pass(round % 100 == 0 ? 1 : 0);
        CHECK(bed.Count() <= 65);
    }

    bed.Pass();
    REQUIRE(bed.Here(kept));
    REQUIRE(bed.world.DestroyActor(source));
    bed.Pass(4);
    CHECK(!bed.Here(kept));
    const ObjectHandle next = bed.Source();
    REQUIRE(bed.Link(next, kept));
    bed.Pass();
    CHECK(bed.Here(kept));
    REQUIRE(bed.world.DestroyActor(kept));
    bed.Pass(2);
    // 번호를 이어받은 것이 앞의 의존을 갖지 않는다.
    const ObjectHandle stranger = bed.Target();
    bed.Pass(2);
    CHECK((bed.Here(next) && !bed.Here(stranger)));
    REQUIRE(bed.Link(next, stranger));
    CHECK(bed.Count() <= 65);
    CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0));
}

// PlayerController가 원본이면 그 사람에게만 간다. 자기 Pawn이면 그 Pawn을 보는 사람에게도 간다.
TEST(NetWorldDependency_ControllersKeepItPrivate) {
    for (const bool fromPawn : {false, true}) {
        DependRange bed;
        const ObjectHandle controller = bed.Spawn(0.0, false);
        REQUIRE(bed.server.SetFilter(controller, NetFilterKind::OwnerOnly));
        REQUIRE(bed.server.SetReplicated(controller, true));
        const ObjectHandle pawn = bed.Spawn(Away);
        REQUIRE(bed.server.SetOwner(pawn, controller));
        bed.server.replication->SyncPlayer(bed.here, controller, pawn);
        const ObjectHandle friendly = bed.Target();
        REQUIRE(bed.Link(fromPawn ? pawn : controller, friendly));
        bed.Pass(2);
        CHECK((bed.Reach(controller, true, false) && bed.Reach(pawn, true, true)));
        CHECK(bed.Reach(friendly, true, fromPawn));
    }
}

// 더하다, 등록하다 메모리가 없어도 두 쪽의 목록이 어긋나지 않고 저절로 회복한다.
TEST(NetWorldDependency_FailedAllocationsAreRetried) {
    enum class When : uint8 {
        Adding,
        Registering
    };
    for (const When when : {When::Adding, When::Registering}) {
        uint32 failures = 0;
        bool reached = true;
        for (uint64 attempt = 1; reached; ++attempt) {
            REQUIRE(attempt < 500);
            DependRange bed;
            const bool isRegistered = when == When::Adding;
            const ObjectHandle source = bed.Spawn(0.0, isRegistered);
            const ObjectHandle target = bed.Spawn(Nowhere, isRegistered);
            for (const ObjectHandle actor : {source, target}) {
                bed.SetRange(actor, static_cast<float>(Range));
                REQUIRE(bed.server.SetFilter(actor, NetFilterKind::Spatial));
            }

            bed.Pass(2);
            if (when == When::Registering) {
                REQUIRE(bed.Link(source, target));
            }

            bed.server.failing.FailOnAttempt(attempt);
            auto added = Result<void>::Success();
            if (when == When::Adding) {
                added = bed.Link(source, target);
            } else {
                for (const ObjectHandle actor : {source, target}) {
                    (void)bed.server.SetReplicated(actor, true);
                }

                bed.Pass();
            }

            reached = bed.server.failing.Attempts() >= attempt;
            failures += reached ? 1 : 0;
            bed.server.failing.DisableFailure();
            if (!added) {
                CHECK((added.Error() == ErrorCode::OutOfMemory && bed.Count() == 0));
                bed.Pass(2);
                CHECK(!bed.Here(target));
                REQUIRE(bed.Link(source, target));
            }

            bed.Pass(2);
            CHECK((bed.Count() == 1 && bed.Reach(target, true, false)));
            bed.Unlink(source, target);
            bed.Pass(4);
            CHECK((bed.Count() == 0 && !bed.Here(target)));
        }

        CHECK(failures > 2);
    }
}

// 딸린 것도 원본이나 대상이 된다. 스스로 복제하게 바뀌어 번호가 달라져도 이어진다.
TEST(NetWorldDependency_CompanionsTakePart) {
    constexpr CrewMember Truck{.replicated = true, .filter = NetFilterKind::Spatial};
    constexpr CrewMember Members[] = {Truck, {.parent = 0}, Truck, {.parent = 2}};
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    link.server.Server().Interest().SetViews(link.connection, views);
    link.Open(Members);
    REQUIRE((link.IsCompanion(1) && link.IsCompanion(3)));
    World& world = link.Server();
    for (const usize index : {0, 2}) {
        WriteCullDistance(world, link.There(index), static_cast<float>(Range));
    }

    MoveActor(world, link.There(2), Vec3d(Nowhere, 0.0, 0.0));
    link.Settle(6);
    CHECK((link.IsJoined(1) && !link.IsJoined(2) && !link.IsJoined(3)));
    // 대상이 딸린 것이면 그것이 든 묶음이 함께 간다.
    REQUIRE(link.server.replication->AddDependency(link.There(1), link.There(3)));
    link.Settle(6);
    CHECK((link.IsJoined(2) && link.IsJoined(3) && link.IsPlaced(3)));
    REQUIRE(link.server.SetReplicated(link.There(1), true));
    REQUIRE(!link.IsCompanion(1));
    link.Settle(6);
    CHECK((link.IsJoined(1) && link.IsJoined(3)));
    link.server.replication->RemoveDependency(link.There(1), link.There(3));
    link.Settle(6);
    CHECK((link.IsJoined(1) && !link.IsJoined(2) && !link.IsJoined(3)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 레벨에 놓인 것도 된다. 레벨을 내리면 없어지고, 다시 올리면 새 Actor이므로 이어지지 않는다.
TEST(NetWorldDependency_PlacedActorsTakePart) {
    GameLogCounter logs(NetAllocator());
    LevelLink link([](World& author, SavedLevel& level, ObjectHandle) noexcept {
        for (const uint32 member : {LevelPlain, LevelDormant}) {
            const ObjectHandle actor = author.FindActorByEntityId(level.entities[member]);
            WriteFilter(author, actor, NetFilterKind::Spatial);
            WriteCullDistance(author, actor, static_cast<float>(Range));
            MoveActor(author, actor, Vec3d(Nowhere, 0.0, 0.0));
        }
    });
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    link.server.Server().Interest().SetViews(link.connection, views);
    const ObjectHandle switcher = link.Add(); // 모두에게 간다
    REQUIRE(!link.OpenServer().IsNull());
    // 레벨을 등록하기 앞이다.
    const ObjectHandle plain = link.There(LevelPlain);
    const ObjectHandle dormant = link.There(LevelDormant);
    REQUIRE((link.server.replication->AddDependency(switcher, plain) &&
             link.server.replication->AddDependency(switcher, dormant)));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(6);
    // 놓인 것은 멀어져도 받는 쪽에 멈춘 채 남는다.
    const auto isNear = [&link](ObjectHandle actor) noexcept {
        const NetRecordState state =
            link.server.Server().RecordState(link.connection, link.server.Find(actor));
        return state == NetRecordState::Creating || state == NetRecordState::Present;
    };
    CHECK((isNear(plain) && link.Follows(LevelPlain)));
    // 뒤에 켠 것이다.
    CHECK(link.server.Find(dormant).IsNull());
    REQUIRE(link.server.SetReplicated(dormant, true));
    link.Settle(6);
    CHECK(isNear(dormant));
    link.server.replication->RemoveDependency(switcher, dormant);
    link.Settle(6);
    CHECK((isNear(plain) && !isNear(dormant)));

    REQUIRE(link.server.replication->AddDependency(plain, dormant));
    REQUIRE(link.Server().DestroyLevel(link.serverLevel));
    link.Settle(3);
    CHECK(link.server.replication->DependencyCount() == 0);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    // 클라이언트는 다시 올리지 않는다. 그래서 오류가 하나 남는다.
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle(6);
    CHECK((!link.server.Find(link.There(LevelPlain)).IsNull() && !isNear(link.There(LevelPlain))));
    CHECK((link.server.replication->DependencyCount() == 0 && logs.errors == 1));
}

} // namespace rocks::net::test::net_world_dependency_tests_file
