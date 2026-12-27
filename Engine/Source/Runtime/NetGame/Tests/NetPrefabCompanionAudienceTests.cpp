#include "NetHostTextTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 딸린 Actor를 누가 받는지의 시험이다(Docs/Design/GameNetworking 6.59절의 "누가 받는가").
namespace rocks::net::test::net_prefab_companion_audience_tests_file {

using world_fixture::PlacedActor;

namespace {

constexpr CrewMember Truck{.replicated = true};
constexpr CrewMember Owned{.replicated = true, .filter = NetFilterKind::OwnerOnly};
constexpr CrewMember Pair[] = {Truck, {}};
constexpr CrewMember Loose[] = {Truck, {}, {}, {}};
constexpr CrewMember Chain[] = {Truck, {.parent = 0}, {.parent = 1}, {.parent = 2}};
constexpr CrewMember OwnedPair[] = {Owned, {.parent = 0}};
// 3번은 트럭에 붙지 않고 스스로 소유자만 받는다.
constexpr CrewMember OwnedCrew[] = {
    Owned, {.parent = 0}, {.parent = 1}, {.filter = NetFilterKind::OwnerOnly}};
constexpr CrewMember TwoTrucks[] = {Truck, Owned, {.parent = 0}, {.parent = 2}, {.parent = 3}};

// 이 연결이 이 인스턴스를 모두 받는지, 하나도 받지 않는지다. 섞이면 거짓이다.
template <typename Client>
bool ReceivesAll(Client& client, usize size, bool expected) noexcept {
    bool same = true;
    for (usize index = 0; index < size; ++index) {
        same = client.Has(index) == expected && same;
    }

    return same;
}

} // namespace

// 부모의 그룹을 풀고 바로 그룹을 없앨 수 있다. 붙은 것이 먼저 따라간다.
TEST(NetPrefabCompanion_GroupsAreRemovedAtOnce) {
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 100);
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Chain);
        NetWorldReplication& replication = *link.server.replication;
        auto group = replication.Replication().AddGroup("Crew");
        REQUIRE(group);
        REQUIRE(replication.Replication().SetGroupMember(group.Value(), link.connection, true));
        REQUIRE(replication.SetActorGroup(link.There(0), group.Value()));
        // 옮긴 것은 등록해 한 번 쓴 뒤부터 적힌다.
        Array<ObjectHandle> others(link.server.allocator);
        for (uint32 count = 0; count < 100; ++count) {
            REQUIRE(others.TryPushBack(link.Add()));
            // 한꺼번에 등록하면 그때 이미 자리가 늘어난다.
            if (count % 10 == 9) {
                link.Settle(1);
            }
        }

        link.Settle();
        auto busy = replication.RemoveGroup(group.Value());
        CHECK((!busy && busy.Error() == ErrorCode::Busy));
        REQUIRE(replication.SetActorGroup(link.There(0), NetGroupId{}));
        // 한 패스에 옮긴 것이 많아 그것을 담을 자리를 늘려야 한다.
        for (usize index = 0; index < others.Size(); ++index) {
            MoveActor(link.Server(), others[index], Vec3d(static_cast<double>(index), 0.0, 0.0));
        }

        link.server.failing.FailOnAttempt(attempt);
        auto removed = replication.RemoveGroup(group.Value());
        failed = link.server.failing.Attempts() >= attempt;
        failures += failed ? 1 : 0;
        link.server.failing.DisableFailure();
        CHECK((removed || (failed && removed.Error() == ErrorCode::Busy)));
        CHECK((removed || replication.RemoveGroup(group.Value())));
        link.Settle();
        CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3)));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }

    CHECK(failures > 0);
}

// 복제하는 것이 위에 없으면 맨 위의 딸린 것을 따른다. 상자를 받지 않는 연결은 뚜껑도 받지 않는다.
TEST(NetPrefabCompanion_FollowsTheTopCompanion) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    NetWorldReplication& replication = *link.server.replication;
    auto crate = replication.Replication().AddGroup("Crate");
    auto lid = replication.Replication().AddGroup("Lid");
    REQUIRE((crate && lid));
    AttachActor(world, link.There(3), ArmOf(world, link.There(2)));
    AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
    REQUIRE(replication.SetActorGroup(link.There(1), crate.Value()));
    REQUIRE(replication.SetActorGroup(link.There(3), lid.Value()));
    link.Settle();
    CHECK((!link.IsJoined(1) && !link.IsJoined(2) && !link.IsJoined(3)));
    REQUIRE(replication.Replication().SetGroupMember(crate.Value(), link.connection, true));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3)));
    CHECK(link.apart == 0);

    // 맨 위의 것이 바뀌면 붙은 것이 모두 따라간다.
    REQUIRE(replication.Replication().SetGroupMember(crate.Value(), link.connection, false));
    REQUIRE(replication.SetActorGroup(link.There(1), NetGroupId{}));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3) && link.apart == 0));

    // 떼면 자기 것을 쓴다. 복제하는 것에 붙으면 그것을 따른다.
    DetachActor(world, link.There(3));
    link.Settle();
    CHECK((link.IsJoined(2) && !link.IsJoined(3)));
    AttachActor(world, link.There(3), ArmOf(world, link.There(2)));
    AttachActor(world, link.There(1), ArmOf(world, link.There(0)));
    REQUIRE(replication.SetActorGroup(link.There(1), crate.Value()));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3) && link.apart == 0));

    // 맨 위의 것이 없어지면 남은 것이 자기 것을 쓴다.
    DetachActor(world, link.There(1));
    link.Settle();
    CHECK((!link.IsJoined(1) && !link.IsJoined(2) && !link.IsJoined(3)));
    REQUIRE(world.DestroyActor(link.There(1)));
    link.Settle();
    CHECK((link.IsPlaced(2) && link.IsPlaced(3) && link.apart == 0));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 그룹은 Actor에 남는다. 시작하기 전에 정한 것도, 복제를 껐다 켠 것도, 붙은 곳이 없는 딸린 것도
// 따른다.
TEST(NetPrefabCompanion_GroupsStayWithTheActor) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Pair);
    World& world = link.Server();
    NetWorldReplication& replication = *link.server.replication;
    auto group = replication.Replication().AddGroup("Crew");
    REQUIRE(group);
    const ObjectHandle late = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedActor>(), true);
    REQUIRE(replication.SetActorGroup(late, group.Value()));
    REQUIRE(replication.SetActorGroup(link.There(1), group.Value()));
    CHECK(replication.RemoveGroup(group.Value()).Error() == ErrorCode::Busy);
    REQUIRE(world.FinishSpawning(late));
    link.Settle();
    CHECK((link.server.Has(late) && link.Remote(late).IsNull()));
    CHECK((link.IsCompanion(1) && !link.IsJoined(1) && link.IsJoined(0)));

    // 껐다 켠 뒤 처음 나가는 패스에도 새지 않는다.
    REQUIRE(link.server.SetReplicated(late, false));
    link.Settle();
    REQUIRE(link.server.SetReplicated(late, true));
    REQUIRE(link.server.SetReplicated(link.There(1), true));
    link.Settle();
    CHECK((link.Remote(late).IsNull() && !link.IsJoined(1)));
    REQUIRE(replication.Replication().SetGroupMember(group.Value(), link.connection, true));
    link.Settle();
    CHECK((link.Matches(late) && link.Matches(link.There(1))));

    // 시작하지 않고 없어진 것은 그룹을 잡고 있지 않는다.
    const ObjectHandle never = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedActor>(), true);
    REQUIRE(replication.SetActorGroup(never, group.Value()));
    REQUIRE(world.DestroyActor(never));
    CHECK(replication.SetActorGroup(never, group.Value()).Error() == ErrorCode::NotFound);
    for (const ObjectHandle actor : {late, link.There(1)}) {
        REQUIRE(replication.SetActorGroup(actor, NetGroupId{}));
    }

    REQUIRE(replication.RemoveGroup(group.Value()));
    CHECK(replication.SetActorGroup(late, group.Value()).Error() == ErrorCode::InvalidArgument);
    link.Settle();
    CHECK((link.Matches(late) && link.Matches(link.There(1))));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 그룹을 정하다 메모리가 없으면 앞의 것이 그대로다.
TEST(NetPrefabCompanion_GroupsSurviveAllocationFailure) {
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 100);
        CrewLink link;
        link.Open(Pair);
        NetWorldReplication& replication = *link.server.replication;
        auto first = replication.Replication().AddGroup("First");
        auto second = replication.Replication().AddGroup("Second");
        REQUIRE((first && second));
        REQUIRE(replication.Replication().SetGroupMember(second.Value(), link.connection, true));
        const ObjectHandle actor = link.There(0);
        REQUIRE(replication.SetActorGroup(actor, first.Value()));
        link.Settle();
        CHECK(!link.IsJoined(0));
        link.server.failing.FailOnAttempt(attempt);
        auto set = replication.SetActorGroup(actor, second.Value());
        failed = link.server.failing.Attempts() >= attempt;
        failures += failed ? 1 : 0;
        link.server.failing.DisableFailure();
        link.Settle();
        CHECK(link.IsJoined(0) == static_cast<bool>(set));
        CHECK(replication.RemoveGroup((set ? second : first).Value()).Error() == ErrorCode::Busy);
        CHECK(replication.RemoveGroup((set ? first : second).Value()));
    }

    CHECK(failures > 0);
}

// 소유 연결은 붙은 곳의 것이고, 붙지 않은 것은 자기 것이다. 소유자가 바뀌거나 연결이 끊긴 자리에
// 다른 연결이 들어와도 남의 것을 받지 않는다.
TEST(NetPrefabCompanion_FollowsTheOwner) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(OwnedCrew);
    NetWorldReplication& replication = *link.server.replication;
    const ObjectHandle first = link.Add();
    const ObjectHandle second = link.Add();
    replication.SyncPlayer(link.connection, first, {});
    uint32 reused = 0;
    {
        LateCrewClient other(link);
        reused = other.other.connection;
        replication.SyncPlayer(reused, second, {});
        for (const bool mine : {true, false, true, false}) {
            const ObjectHandle owner = mine ? first : second;
            for (const usize index : {0, 3}) {
                REQUIRE(link.server.SetOwner(link.There(index), owner));
            }

            link.Settle();
            other.Receive();
            for (usize index = 0; index < link.size; ++index) {
                CHECK(link.IsJoined(index) == mine);
            }

            CHECK(ReceivesAll(other, link.size, !mine));
            CHECK((!mine || (link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3))));
        }

        replication.SyncPlayer(reused, {}, {});
        replication.RemoveConnection(reused);
    }

    LateCrewClient next(link);
    CHECK(next.other.connection == reused);
    next.Receive();
    CHECK(ReceivesAll(next, link.size, false));
    replication.SyncPlayer(next.other.connection, second, {});
    next.Receive();
    CHECK(ReceivesAll(next, link.size, true));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 받는 연결을 맞추는 패스에서 어느 할당이 실패해도 다음에 맞춘다. 배치만 먼저 쓰고 잊으면 숨은
// 트럭에 붙은 것이 모두에게 남는다.
TEST(NetPrefabCompanion_AudienceSurvivesAllocationFailure) {
    enum class Change : uint8 {
        Hide,
        Show,
        Reattach,
        Detach
    };
    uint32 total = 0;
    for (const Change change : {Change::Hide, Change::Show, Change::Reattach, Change::Detach}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 1'000);
            GameLogCounter logs(NetAllocator());
            CrewLink link;
            link.Open(TwoTrucks);
            World& world = link.Server();
            if (change == Change::Show || change == Change::Detach) {
                AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
                link.Settle();
                CHECK((!link.IsJoined(2) && !link.IsJoined(4)));
            }

            if (change == Change::Hide) {
                REQUIRE(link.server.Configure(link.There(0), NetFilterKind::OwnerOnly, false));
            } else if (change == Change::Show) {
                REQUIRE(link.server.Configure(link.There(1), NetFilterKind::Always, false));
            } else if (change == Change::Reattach) {
                AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
            } else {
                DetachActor(world, link.There(2));
            }

            link.server.failing.FailOnAttempt(attempt);
            link.server.Frame();
            (void)link.Exchange();
            failed = link.server.failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            link.server.failing.DisableFailure();
            link.Settle();
            const bool visible = change == Change::Show || change == Change::Detach;
            bool same = true;
            for (const usize index : {2, 3, 4}) {
                same = same && link.server.Reaches(link.connection, link.There(index)) == visible &&
                       link.IsJoined(index) == visible && (!visible || link.IsPlaced(index));
            }

            if (!same || logs.warnings != 0 || link.error != ErrorCode::None) {
                printf("  change %u attempt %llu: error %u, %s\n", static_cast<uint32>(change),
                       static_cast<unsigned long long>(attempt), static_cast<uint32>(link.error),
                       logs.last);
                CHECK(false);
            }
        }

        // 붙은 곳만 바뀌면 할당하지 않을 수 있다.
        CHECK((failures > 0 || change == Change::Reattach || change == Change::Detach));
        total += failures;
    }

    CHECK(total > 4);
}

// 등록을 기다리던 부모가 등록되지 않게 되면 그 위의 것을, 없으면 자기 값을 따른다.
TEST(NetPrefabCompanion_LeavesAParentThatNeverRegisters) {
    enum class End : uint8 {
        Refused,
        TurnedOff,
        Stopped,
        Destroyed
    };
    for (const End end : {End::Refused, End::TurnedOff, End::Stopped, End::Destroyed}) {
        // 0번은 쓰지 않는다. 인스턴스의 둘과 filler로 찬다.
        CrewLink link(true, NetServerReplicationDesc{.maxObjects = 4});
        link.Open(OwnedPair);
        const ObjectHandle filler = link.Add();
        World& world = link.Server();
        const ObjectHandle late = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedActor>(), true);
        AttachActor(world, link.There(1), ArmOf(world, late));
        link.Settle();
        // 아직 모르므로 앞의 것을 둔다.
        CHECK((link.IsCompanion(1) && !link.IsJoined(1) && link.Matches(filler)));
        GameLogCounter logs(NetAllocator());
        if (end == End::TurnedOff) {
            REQUIRE(link.server.SetReplicated(late, false));
        } else if (end == End::Stopped) {
            REQUIRE(link.server.Stop(late, true));
        }

        if (end == End::Destroyed) {
            REQUIRE(world.DestroyActor(late));
        } else {
            REQUIRE(world.FinishSpawning(late));
        }

        link.Settle();
        CHECK((!link.server.Has(late) && link.IsPlaced(1)));
        CHECK((logs.errors == (end == End::Refused ? 1u : 0u) && logs.warnings == 0));
        CHECK(link.error == ErrorCode::None);
    }
}

// 같은 레벨을 두 번 올려 거절한 쪽에 놓인 것에 붙어도 기다리지 않는다.
TEST(NetPrefabCompanion_AttachedToARefusedLevel) {
    CrewLink link;
    SavedLevel first(link.server.allocator, link.server.types, nullptr, nullptr);
    SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
    link.Build(Pair);
    World& world = link.Server();
    REQUIRE(!first.Open(world, link.server.types).IsNull());
    REQUIRE(!again.Open(world, link.server.types).IsNull());
    link.Settle();
    const ObjectHandle placed = world.FindActorByEntityId(again.entities[LevelPlain]);
    REQUIRE((!placed.IsNull() && !link.server.Has(placed)));
    link.Launch();
    AttachActor(world, link.There(1), ArmOf(world, placed));
    link.Settle();
    CHECK((link.IsCompanion(1) && link.IsPlaced(1)));
}

// 서버를 열기 전에 올린 레벨의 것에 붙어도 그렇다.
TEST(NetPrefabCompanion_AttachedToAnUnknownLevel) {
    CrewLink author;
    author.Build(Pair);
    ServerWorld server({}, false);
    World& world = *server.world;
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    REQUIRE(!saved.Open(world, server.types).IsNull());
    REQUIRE(server.Open());
    PrefabShelf shelf(world, server.types, server.names, server.objects);
    author.Fill(shelf, Crew, Span<const ObjectHandle>(author.authored, author.size));
    SpawnPrefabParams params;
    params.level = world.PersistentLevel();
    auto spawned = SpawnPrefabArchetype(*shelf.Prefabs(), shelf.Get(Crew), params);
    REQUIRE((spawned && spawned.Value().actors.Size() == 2));
    const ObjectHandle placed = world.FindActorByEntityId(saved.entities[LevelPlain]);
    REQUIRE((!placed.IsNull() && !server.Has(placed)));
    const ObjectHandle wall = spawned.Value().actors[1];
    AttachActor(world, wall, ArmOf(world, placed));
    server.Frame();
    server.Send();
    CHECK(server.Server().IsCompanion(server.Find(wall)));
}

// 스트리밍하는 셀에 놓인 것에 붙으면 그때의 자리에 서고 따라가지 않는다. prefab마다 한 번 알린다.
TEST(NetPrefabCompanion_AttachedToAStreamingCell) {
    CrewLink link;
    link.Open(Pair);
    SavedLevel saved(link.server.allocator, link.server.types, nullptr, nullptr);
    World& world = link.Server();
    REQUIRE(!saved.Open(world, link.server.types, {.cell = 1}).IsNull());
    REQUIRE(!saved.Open(link.Client(), link.client.types, {.cell = 1}).IsNull());
    link.Settle();
    const ObjectHandle placed = world.FindActorByEntityId(saved.entities[LevelPlain]);
    REQUIRE((!placed.IsNull() && !link.Remote(placed).IsNull()));
    GameLogCounter logs(NetAllocator());
    AttachActor(world, link.There(1), ArmOf(world, placed));
    link.Settle();
    const Vec3d start = LocationOf(world, link.There(1));
    const auto stands = [&]() noexcept {
        const ObjectHandle mine = link.Here(1);
        return link.client.IsLive(mine) &&
               ParentOf(link.Client(), RootOf(link.Client(), mine)).IsNull() &&
               IsNear(LocationOf(link.Client(), mine), start, WorldTolerance);
    };
    CHECK((stands() && logs.warnings == 1));
    CHECK(Has(StringView(logs.last), "streaming level"));
    MoveActor(world, placed, Vec3d(0.0, 0.0, 700.0));
    link.Settle();
    CHECK(!IsNear(LocationOf(world, link.There(1)), start, WorldTolerance));
    CHECK((stands() && logs.warnings == 1 && link.error == ErrorCode::None));
}

// 클라이언트가 만들 수 없는 것은 prefab마다 한 번 알리고 뺀다. 옆의 것은 그대로 간다.
TEST(NetPrefabCompanion_RefusedOnesAreToldOnce) {
    CrewLink link;
    link.Build(Pair);
    World& source = link.Source();
    const ObjectHandle wall = link.authored[1];
    for (usize count = ComponentCountOf(source, wall); count < NetObjectOrigin::MaxPlacedIndex + 1;
         ++count) {
        (void)AddArm(source, wall, RootOf(source, wall), Vec3d::Zero(), false);
    }

    link.Publish(Crew, Span<const ObjectHandle>(link.authored, link.size));
    GameLogCounter logs(NetAllocator());
    for (uint32 round = 0; round < 2; ++round) {
        link.Launch();
        link.Settle();
        CHECK((link.Matches(link.There(0)) && link.IdOf(1).IsNull()));
        StringBuilder<> text(NetAllocator());
        link.server.replication->WhyNotReplicated(link.There(1), text);
        CHECK(Has(text.View(), "was left out"));
        CHECK((logs.warnings == 1 && logs.errors == 0));
    }

    CHECK(Has(StringView(logs.last), "more than 1023 components"));
}

} // namespace rocks::net::test::net_prefab_companion_audience_tests_file
