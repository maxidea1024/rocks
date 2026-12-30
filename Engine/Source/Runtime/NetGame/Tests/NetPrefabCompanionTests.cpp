#include "NetHostTextTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

// 딸린 Actor가 언제 생기고 없어지는지의 시험이다(Docs/Design/GameNetworking 6.59절). 0번이 복제하는
// 트럭이고 나머지가 딸린 것이다.
namespace rocks::net::test::net_prefab_companion_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedCrate;

namespace {

constexpr CrewMember Truck{.replicated = true};
constexpr CrewMember Wall{};
constexpr CrewMember Pair[] = {Truck, Wall};
constexpr CrewMember Trio[] = {Truck, Wall, Wall};
constexpr CrewMember WithServerOnly[] = {Truck, {.createOnClients = false}, Wall};
constexpr CrewMember NoneReplicated[] = {Wall, Wall, Wall};
constexpr CrewMember WithHat[] = {Truck, {.parent = 0}, Wall};
constexpr CrewMember OwnedScope[] = {
    {.replicated = true, .filter = NetFilterKind::OwnerOnly}, {.parent = 0}, {.parent = 1}};
constexpr CrewMember Tower[] = {Truck, {.parent = 0}, {.parent = 1}, Wall};

bool WhyNotHas(CrewLink& link, ObjectHandle actor, StringView part) noexcept {
    StringBuilder<> text(NetAllocator());
    link.server.replication->WhyNotReplicated(actor, text);
    const bool found = Has(text.View(), part);
    if (!found) {
        printf("  %.*s\n", static_cast<int>(text.View().ByteCount()), text.View().Data());
    }

    return found;
}

int32 ScoreOfPlaced(World& world, ObjectHandle actor) noexcept {
    auto score =
        world.With<PlacedActor>(actor, [](PlacedActor& value) noexcept { return value.score; });
    CHECK(score);
    return score ? score.Value() : -1;
}

} // namespace

// 처음 상태만 가고 그 뒤의 이동과 값은 가지 않는다. 신원은 서버와 같다.
TEST(NetPrefabCompanion_ArrivesOnce) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Trio);
    CHECK((!link.IsCompanion(0) && link.Matches(link.There(0))));
    for (const usize index : {1, 2}) {
        CHECK(link.IsPlaced(index));
        CHECK(link.HasSameParts(link.There(index)));
        CHECK(link.Client().GetEntityId(link.Here(index)) ==
              link.Server().GetEntityId(link.There(index)));
        // 복제 클래스라 레벨에 놓인 것처럼 권한이 없다.
        CHECK(!link.client.HasAuthority(link.Here(index)));
    }

    const Vec3d first = LocationOf(link.Client(), link.Here(1));
    MoveActor(link.Server(), link.There(1), Vec3d(0.0, 0.0, 700.0));
    CHECK(link.Server().With<PlacedActor>(link.There(1),
                                          [](PlacedActor& value) noexcept { value.score = 5; }));
    MarkField(link.Server(), link.There(1), "score");
    link.Settle();
    CHECK(IsNear(LocationOf(link.Client(), link.Here(1)), first, WorldTolerance));
    CHECK(ScoreOfPlaced(link.Client(), link.Here(1)) == 0);
    // 늦게 들어온 연결은 그때의 자리와 값으로 시작한다.
    LateCrewClient late(link);
    late.Receive();
    REQUIRE((late.Has(0) && late.Has(1) && late.Has(2)));
    CHECK(IsNear(LocationOf(*late.other.client.world, late.Here(1)), Vec3d(0.0, 0.0, 700.0),
                 WorldTolerance));
    CHECK(ScoreOfPlaced(*late.other.client.world, late.Here(1)) == 5);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 복제 클래스가 아니면 이쪽에 권한이 있다.
TEST(NetPrefabCompanion_PlainClassesHaveAuthorityHere) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    ObjectHandle roots[] = {link.Author<PlacedCrate>(true), link.Author<PlacedCrate>(false)};
    link.Publish(Crew, roots);
    auto spawned = link.TrySpawn(Crew);
    REQUIRE((spawned && spawned.Value().actors.Size() == 2));
    link.Settle();
    uint32 companions = 0;
    for (const ObjectHandle actor : spawned.Value().actors) {
        const ObjectHandle mine = link.Remote(actor);
        const bool companion = link.server.Server().IsCompanion(link.server.Find(actor));
        REQUIRE(link.client.IsLive(mine));
        CHECK(link.client.HasAuthority(mine) == companion);
        companions += companion ? 1 : 0;
    }

    CHECK(companions == 1);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 옆의 복제하는 것이 없어지거나 복제를 꺼도 남고, 서버에서 없앤 것만 없어진다.
TEST(NetPrefabCompanion_LivesUntilTheServerDestroysIt) {
    for (const bool destroys : {false, true}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Trio);
        const ObjectHandle truck = link.Here(0);
        const ObjectHandle wall = link.Here(1);
        const NetObjectId id = link.IdOf(1);
        if (destroys) {
            REQUIRE(link.Server().DestroyActor(link.There(0)));
        } else {
            CHECK(link.server.SetReplicated(link.There(0), false));
        }

        link.Settle();
        CHECK(!link.client.IsLive(truck));
        CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IdOf(1) == id));
        REQUIRE(link.Server().DestroyActor(link.There(1)));
        link.Settle();
        CHECK((!link.client.IsLive(wall) && link.IsPlaced(2)));
        LateCrewClient late(link);
        late.Receive();
        CHECK(late.Has(2));
        CHECK(CountPlaced(*late.other.client.world) == 1);
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 접속자가 없는 동안 생겼다 없어진 것은 번호를 남기지 않는다.
TEST(NetPrefabCompanion_ComesAndGoesWithoutConnections) {
    CrewLink link;
    link.Build(Trio);
    link.server.replication->RemoveConnection(link.connection);
    link.server.Send();
    const uint32 before = link.server.Server().ObjectCount();
    for (uint32 round = 0; round < 3; ++round) {
        link.Launch();
        link.server.Frame();
        link.server.Send();
        CHECK((link.IsCompanion(1) && link.IsCompanion(2)));
        for (const ObjectHandle actor : {link.There(0), link.There(1), link.There(2)}) {
            REQUIRE(link.Server().DestroyActor(actor));
        }

        link.server.Frame();
        link.server.Send();
        link.server.Send();
        CHECK(link.server.Server().ObjectCount() == before);
    }
}

// OnAwake에서 켠 것은 처음부터 보통의 것이다.
TEST(NetPrefabCompanion_ReplicationTurnedOnWhileAwaking) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Build(Pair);
    PlacedActor::SetHook(
        [](PlacedActor& actor, PlacedActor::Moment moment, void*) noexcept {
            return moment == PlacedActor::Moment::Awake && actor.GetWorld().HasAuthority()
                       ? actor.SetReplicated(true)
                       : Result<void>::Success();
        },
        nullptr);
    link.Launch();
    link.Settle();
    PlacedActor::SetHook(nullptr, nullptr);
    CHECK((!link.IsCompanion(1) && link.Matches(link.There(1))));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 시작 알림 뒤, 보내기 앞에 켠 것도 그렇다. 딸린 것으로 먼저 가지 않는다.
TEST(NetPrefabCompanion_ReplicationTurnedOnInTheSameFrame) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Build(Pair);
    link.Launch();
    link.server.Frame();
    CHECK(link.IdOf(1).IsNull());
    CHECK(link.server.SetReplicated(link.There(1), true));
    link.server.Send();
    CHECK(link.server.Server().ObjectCount() == 2);
    link.Settle();
    CHECK((!link.IsCompanion(1) && link.Matches(link.There(1))));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 뒤에 켜면 새 번호의 보통의 것으로 다시 생긴다. 새 것의 생성이 앞의 것의 파괴보다 먼저 닿아도,
// 뒤에 닿아도 하나만 남는다. 껐다 켜도 딸린 것으로 돌아가지 않는다.
TEST(NetPrefabCompanion_ReplicationTurnedOnLater) {
    for (const bool splits : {false, true}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Trio);
        const ObjectHandle before = link.Here(1);
        const NetObjectId id = link.IdOf(1);
        const Guid entity = link.Server().GetEntityId(link.There(1));
        CHECK(link.server.SetReplicated(link.There(1), true));
        link.server.Frame();
        CHECK((link.IdOf(1) != id && !link.IsCompanion(1)));
        if (splits) {
            // 파괴를 담은 첫 패킷을 잃는다. 다시 보낼 때는 생성이 이미 갔다.
            HeldPacket lost;
            link.Hold(lost);
            (void)link.Resolve(lost, false);
        }

        link.Settle();
        CHECK(!link.client.IsLive(before));
        CHECK(link.Matches(link.There(1)));
        CHECK(link.Client().FindActorByEntityId(entity) == link.Here(1));
        CHECK(CountPlaced(link.Client()) == 3);
        MoveActor(link.Server(), link.There(1), Vec3d(9.0, 8.0, 7.0));
        link.Settle();
        CHECK((link.Matches(link.There(1)) && link.IsPlaced(2)));
        CHECK(link.server.SetReplicated(link.There(1), false));
        link.Settle();
        CHECK(link.IdOf(1).IsNull());
        CHECK(CountPlaced(link.Client()) == 2);
        CHECK(WhyNotHas(link, link.There(1), "replicated before"));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// createOnClients를 끈 것은 서버에만 있다.
TEST(NetPrefabCompanion_ServerOnlyActorsStayOnTheServer) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(WithServerOnly);
    CHECK((link.IdOf(1).IsNull() && link.IsPlaced(2)));
    CHECK(CountPlaced(link.Client()) == 2);
    CHECK(WhyNotHas(link, link.There(1), "CreateOnClients is off"));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 복제하는 것이 하나도 없으면 아무것도 가지 않는다. 뒤늦게 하나를 켜면 나머지가 딸려 간다.
TEST(NetPrefabCompanion_WaitsForAReplicatedMember) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(NoneReplicated);
    CHECK(link.server.Server().ObjectCount() == 0);
    CHECK(CountPlaced(link.Client()) == 0);
    CHECK(WhyNotHas(link, link.There(1), "once another actor of its prefab instance"));
    CHECK(link.server.SetReplicated(link.There(2), true));
    link.Settle();
    CHECK((link.IsPlaced(0) && link.IsPlaced(1) && link.Matches(link.There(2))));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 이쪽에서 옮기고, 떼고, 없앨 수 있고 서버의 값이 다시 와도 되돌리지 않는다. 범위를 나갔다 오면
// 새로 생긴다.
TEST(NetPrefabCompanion_BelongsToThisClient) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(WithHat);
    CHECK((link.IsPlaced(1) && link.IsPlaced(2)));
    DetachActor(link.Client(), link.Here(1));
    MoveActor(link.Client(), link.Here(1), Vec3d(1.0, 2.0, 3.0));
    REQUIRE(link.Client().DestroyActor(link.Here(2)));
    // 서버의 전체 상태를 다시 보내게 한다.
    for (const usize index : {0, 1, 2}) {
        link.server.Server().Resend(link.connection, link.IdOf(index));
    }

    MoveActor(link.Server(), link.There(0), Vec3d(0.0, 50.0, 0.0));
    link.Settle();
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Here(1))).IsNull());
    CHECK(IsNear(LocationOf(link.Client(), link.Here(1)), Vec3d(1.0, 2.0, 3.0), LocalTolerance));
    CHECK(CountPlaced(link.Client()) == 2);
    CHECK(link.IsCompanion(2)); // 서버에는 그대로 있다
    for (const usize index : {1, 2}) {
        CHECK(link.server.Configure(link.There(index), NetFilterKind::OwnerOnly, false));
    }

    CHECK(link.server.Configure(link.There(0), NetFilterKind::OwnerOnly, false));
    link.Settle();
    CHECK(CountPlaced(link.Client()) == 0);
    for (const usize index : {0, 1, 2}) {
        CHECK(link.server.Configure(link.There(index), NetFilterKind::Always, false));
    }

    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.Matches(link.There(0))));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 수명이 다해 이쪽에서 없어지는 것도, 이쪽 코드가 component를 더하는 것도 알릴 일이 아니다.
TEST(NetPrefabCompanion_LocalChangesAreNotTold) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Trio);
    (void)AddMount(link.Client(), link.Here(1), RootOf(link.Client(), link.Here(1)));
    CHECK(link.Client().With<Actor>(link.Here(2),
                                    [](Actor& value) noexcept { return value.SetLifeSpan(0.05); }));
    link.Settle(10);
    CHECK((link.IsJoined(1) && !link.IsJoined(2) && link.IsCompanion(2)));
    // 이미 없는 것의 파괴다.
    REQUIRE(link.Server().DestroyActor(link.There(2)));
    link.Settle();
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 딸린 것의 설정, component, subobject가 바뀌거나 다른 Actor의 등록이 메모리로 밀려도 번호가
// 그대로다. 붙은 것의 목록도 바뀌지 않는다.
TEST(NetPrefabCompanion_KeepsItsNumber) {
    CrewLink link;
    link.Open(Trio);
    const NetObjectId id = link.IdOf(1);
    const ObjectHandle mine = link.Here(1);
    const ObjectHandle wall = link.There(1);
    const auto kept = [&]() noexcept {
        link.Settle();
        return link.IdOf(1) == id && link.IsCompanion(1) && link.Here(1) == mine &&
               link.client.IsLive(mine) && link.server.Server().Parts(id).Size() == 2;
    };
    CHECK(link.server.Configure(wall, NetFilterKind::Always, true));
    CHECK(kept());
    CHECK(link.SetFollows(wall, false));
    CHECK(kept());
    CHECK(link.SetFollows(wall, true));
    CHECK(kept());
    const ObjectHandle arm =
        AddArm(link.Server(), wall, RootOf(link.Server(), wall), Vec3d(1.0, 0.0, 0.0));
    (void)AddMount(link.Server(), wall, RootOf(link.Server(), wall));
    CHECK(kept());
    FlagComponent(link.Server(), arm, false);
    FlagComponent(link.Server(), ArmOf(link.Server(), wall), true);
    CHECK(kept());
    const RootRef<Object> item = link.server.Item(wall);
    CHECK(link.server.AddItem(wall, item.Handle()));
    CHECK(kept());
    CHECK(link.server.RemoveItem(wall, item.Handle()));
    CHECK(link.server.SetOwner(wall, link.There(0)));
    CHECK(kept());
    CHECK(link.server.Stop(wall, true)); // 켜지 않은 것에는 아무 일도 하지 않는다
    CHECK(kept());
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        const ObjectHandle other = link.Add();
        link.server.failing.FailOnAttempt(attempt);
        link.server.Frame();
        (void)link.Exchange();
        failed = link.server.failing.Attempts() >= attempt;
        failures += failed ? 1 : 0;
        link.server.failing.DisableFailure();
        CHECK((kept() && link.Matches(other)));
        REQUIRE(link.Server().DestroyActor(other));
        link.Settle();
    }

    CHECK(failures > 0);
    CHECK(link.error == ErrorCode::None);
}

// 딸린 것의 그룹은 떼어진 뒤에 쓴다. 붙어 있는 동안은 붙은 곳의 그룹을 따른다.
TEST(NetPrefabCompanion_OwnGroupWaitsUntilDetached) {
    CrewLink link;
    link.Open(WithHat);
    auto group = link.server.Server().AddGroup("Crew");
    REQUIRE(group);
    REQUIRE(link.server.replication->SetActorGroup(link.There(1), group.Value()));
    link.Settle();
    CHECK((link.IsCompanion(1) && link.IsPlaced(1)));

    REQUIRE(link.server.replication->SetActorGroup(link.There(0), group.Value()));
    REQUIRE(link.server.replication->SetActorGroup(link.There(1), NetGroupId{}));
    link.Settle();
    CHECK((!link.IsJoined(0) && !link.IsJoined(1) && link.IsPlaced(2)));

    // 떼면 자기 것을 쓴다.
    DetachActor(link.Server(), link.There(1));
    link.Settle();
    CHECK((!link.IsJoined(0) && link.IsPlaced(1)));
    REQUIRE(link.server.replication->SetActorGroup(link.There(1), group.Value()));
    link.Settle();
    CHECK((!link.IsJoined(1) && link.IsPlaced(2) && link.error == ErrorCode::None));
}

// 아직 등록되지 않은 OwnerOnly 부모에 붙은 것은 소유하지 않은 연결에 한 번도 가지 않는다.
TEST(NetPrefabCompanion_NeverPrecedesItsParent) {
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 10'000);
        CrewLink link;
        link.Build(OwnedScope);
        link.Launch();
        link.server.failing.FailOnAttempt(attempt);
        for (uint32 step = 0; step < 5; ++step) {
            link.server.Frame();
            (void)link.Exchange();
            if (step == 0) {
                failed = link.server.failing.Attempts() >= attempt;
                failures += failed ? 1 : 0;
                link.server.failing.DisableFailure();
            }

            for (const usize index : {0, 1, 2}) {
                CHECK(!link.server.Reaches(link.connection, link.There(index)));
            }

            CHECK(CountPlaced(link.Client()) == 0);
        }

        CHECK((link.IsCompanion(1) && link.IsCompanion(2)));
        CHECK(link.error == ErrorCode::None);
    }

    CHECK(failures > 0);
}

// 도구가 딸린 것임을 두 쪽에서 보이고, 수를 센다.
TEST(NetPrefabCompanion_DiagnosticsTellThemApart) {
    CrewLink link;
    REQUIRE(link.server.stats.TryInitialize(NetStatScope::Host));
    link.Open(Trio);
    StringBuilder<> there(NetAllocator());
    StringBuilder<> here(NetAllocator());
    CHECK(link.server.Server().DescribeObject(link.IdOf(1), {}, NetValueContext{}, there));
    CHECK(link.client.receiver->Replication().DescribeObject(link.IdOf(1), {}, here));
    CHECK((Has(there.View(), ", companion") && Has(here.View(), ", companion")));
    there.Clear();
    CHECK(link.server.Server().DescribeObject(link.IdOf(0), {}, NetValueContext{}, there));
    CHECK(!Has(there.View(), ", companion"));
    CHECK(link.server.stats.Value(StatReplCompanions) == 2.0);
    REQUIRE(link.Server().DestroyActor(link.There(1)));
    link.Settle();
    CHECK(link.server.stats.Value(StatReplCompanions) == 1.0);
}

// 등록하고 만드는 동안 어느 할당이 실패해도 다음 단계에 이어진다.
TEST(NetPrefabCompanion_SurvivesAllocationFailure) {
    enum class Memory : uint8 {
        ClientObjects,
        ServerObjects,
        Replication
    };
    for (const Memory memory :
         {Memory::ClientObjects, Memory::ServerObjects, Memory::Replication}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 10'000);
            GameLogCounter logs(NetAllocator());
            CrewLink link;
            link.Build(Tower);
            link.Launch();
            rocks::test::NFailAllocator& failing =
                memory == Memory::ClientObjects   ? link.client.objects
                : memory == Memory::ServerObjects ? link.server.objects
                                                  : link.server.failing;
            failing.FailOnAttempt(attempt);
            link.server.Frame();
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            link.Settle(4);
            const bool placed = link.Matches(link.There(0)) && link.IsPlaced(1) &&
                                link.IsPlaced(2) && link.IsPlaced(3) &&
                                CountPlaced(link.Client()) == 4;
            const uint32 allowed = memory == Memory::Replication ? 1 : 0;
            if (!placed || link.error != ErrorCode::None || logs.errors > allowed) {
                printf("  memory %u attempt %llu: error %u, %s\n", static_cast<uint32>(memory),
                       static_cast<unsigned long long>(attempt), static_cast<uint32>(link.error),
                       logs.last);
                CHECK(false);
            }
        }

        CHECK(failures > 0);
    }
}

// 번호가 모자라면 한 번 알리고 자리가 나면 잇는다.
TEST(NetPrefabCompanion_WaitsForNumbers) {
    // 0번은 쓰지 않는다. 셋이 든다.
    CrewLink link(true, NetServerReplicationDesc{.maxObjects = 4});
    link.Build(Trio);
    const ObjectHandle filler = link.Add();
    link.Settle();
    GameLogCounter logs(NetAllocator());
    link.Launch();
    link.Settle();
    CHECK((link.IsCompanion(1) && link.IdOf(2).IsNull()));
    CHECK(logs.warnings == 1);
    CHECK(WhyNotHas(link, link.There(2), "next send pass"));
    REQUIRE(link.Server().DestroyActor(filler));
    link.Settle();
    CHECK(link.IsCompanion(2));
    CHECK(logs.warnings == 1);
}

} // namespace rocks::net::test::net_prefab_companion_tests_file
