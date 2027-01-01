#include "../Private/NetPlacedParts.h"
#include "NetWorldLevelTestSupport.h"

#include <Core/Move.h>
#include <NetReplication/NetLevelRoster.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 서버가 내보낸 레벨의 명단을 바뀔 때마다 읽을 수 있다(Docs/Design/GameNetworking 7.58절).
namespace rocks::net::test::net_world_level_list_tests_file {

namespace {

bool IsSame(const NetLevelRoster& left, const NetLevelRoster& right) noexcept {
    bool isSame = left.isComplete == right.isComplete &&
                  left.waitingLevels == right.waitingLevels &&
                  left.levels.Size() == right.levels.Size();
    for (usize index = 0; isSame && index < left.levels.Size(); ++index) {
        isSame = left.levels[index].key == right.levels[index].key &&
                 left.levels[index].rosterHash == right.levels[index].rosterHash;
    }

    return isSame;
}

// 서버처럼, 바뀌었다고 할 때만 명단을 읽는다.
struct Watch {
    explicit Watch(NetWorldReplication& target) noexcept : replication(target) {
    }

    // 바뀌었다고 했는지다. 바뀌었다고 하지 않았으면 읽어 둔 것이 지금 것과 같아야 한다.
    bool Look() noexcept {
        const bool hasChanged = replication.HaveLevelsChanged();
        NetLevelRoster now;
        CHECK(replication.TryListLevels(now));
        CHECK(!replication.HaveLevelsChanged());
        CHECK(hasChanged || IsSame(now, roster));
        roster = Move(now);
        return hasChanged;
    }

    NetWorldReplication& replication;
    NetLevelRoster roster;
};

} // namespace

TEST(NetWorldLevelList_FollowsTheLoadedLevels) {
    LevelLink link;
    Watch watch(*link.server.replication);
    // 레벨이 없어도 처음에는 읽을 것이 있다.
    CHECK(watch.Look());
    link.Settle();
    (void)watch.Look();
    CHECK(watch.roster.isComplete && watch.roster.levels.IsEmpty());
    CHECK(watch.roster.waitingLevels == 0);

    const ObjectHandle first = link.OpenServer();
    CHECK(watch.Look() && watch.roster.isComplete);
    REQUIRE(watch.roster.levels.Size() == 1);
    const NetLevelRosterItem& item = watch.roster.levels[0];
    const NetLevelFacts facts = ReadNetLevel(link.Server(), first);
    CHECK(item.key == facts.key && item.rosterHash == facts.rosterHash);
    CHECK(item.name.View() == StringView("Placed") && item.memberCount == 3);
    CHECK(item.isPersistent == facts.persistent && item.isPlaced == facts.placed);

    // 구성원이 바뀌어도 명단은 그대로다.
    REQUIRE(link.Server().DestroyActor(link.There(LevelPlain)));
    REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
    link.Settle();
    CHECK(!watch.Look());

    SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
    LevelOpening elsewhere;
    elsewhere.instance = Guid{1, 2};
    elsewhere.offset = {100.0, 0.0, 0.0};
    const ObjectHandle second = again.Open(link.Server(), link.server.types, elsewhere);
    REQUIRE(!second.IsNull());
    CHECK(watch.Look() && watch.roster.isComplete);
    REQUIRE(watch.roster.levels.Size() == 2);
    CHECK(watch.roster.levels[0].isPlaced != watch.roster.levels[1].isPlaced);

    REQUIRE(link.Server().DestroyLevel(first));
    link.Settle();
    CHECK(watch.Look() && watch.roster.levels.Size() == 1 && watch.roster.levels[0].isPlaced);
    REQUIRE(link.Server().DestroyLevel(second));
    link.Settle();
    CHECK(watch.Look() && watch.roster.levels.IsEmpty() && watch.roster.isComplete);
}

// 거절한 레벨은 명단에 없고, 기다릴 것도 아니다. 놓인 Actor를 다 올리지 못한 레벨은
// NetWorldLevel_IncompleteLevelsAreNotJoined가 본다.
TEST(NetWorldLevelList_RefusedLevelsAreNotAwaited) {
    LevelLink link;
    Watch watch(*link.server.replication);
    link.OpenBoth();
    SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
    REQUIRE(!again.Open(link.Server(), link.server.types).IsNull());
    link.Settle();
    CHECK(watch.Look() && watch.roster.isComplete && watch.roster.levels.Size() == 1);
    CHECK(watch.roster.waitingLevels == 0);
}

// 번호의 자리를 기다리는 레벨은 따로 센다. 자리가 나면 명단에 든다.
TEST(NetWorldLevelList_WaitingLevelsAreCounted) {
    NetServerReplicationDesc desc;
    desc.maxObjects = 5; // 0번은 쓰지 않는다
    ServerWorld server(desc);
    const ObjectHandle first = server.Spawn(ObjectTypeIdOf<world_fixture::ReplicatedActor>(), true);
    REQUIRE(!server.Spawn(ObjectTypeIdOf<world_fixture::ReplicatedActor>(), true).IsNull());
    server.Frame();
    server.Send();
    Watch watch(*server.replication);
    CHECK(watch.Look());
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*server.world, server.types).IsNull());
    server.Send();
    CHECK(watch.Look() && watch.roster.levels.IsEmpty());
    CHECK(watch.roster.waitingLevels == 1 && watch.roster.isComplete);
    // 읽어 둔 것에 다시 읽어도 더해지지 않는다.
    REQUIRE(server.replication->TryListLevels(watch.roster));
    CHECK(watch.roster.waitingLevels == 1);
    server.Send();
    CHECK(!watch.Look());
    REQUIRE(server.world->DestroyActor(first));
    server.Frame();
    server.Send(); // 아는 연결이 없으므로 파괴되자마자 자리가 났다
    CHECK(watch.Look() && watch.roster.levels.Size() == 1);
    CHECK(watch.roster.waitingLevels == 0 && watch.roster.isComplete);
}

// 메모리가 없어 등록하지 못한 레벨이 자리를 기다리게 되거나, 자리를 얻고도 다 등록하지 못하면 그때
// 다시 알린다.
TEST(NetWorldLevelList_WaitingIsToldLate) {
    uint32 waitedLate = 0;
    uint32 unfinished = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 400);
        NetServerReplicationDesc desc;
        desc.maxObjects = 5; // 0번은 쓰지 않는다
        ServerWorld server(desc);
        const ObjectHandle first =
            server.Spawn(ObjectTypeIdOf<world_fixture::ReplicatedActor>(), true);
        REQUIRE(!server.Spawn(ObjectTypeIdOf<world_fixture::ReplicatedActor>(), true).IsNull());
        server.Frame();
        server.Send();
        Watch watch(*server.replication);
        (void)watch.Look();
        SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
        server.failing.FailOnAttempt(attempt);
        REQUIRE(!saved.Open(*server.world, server.types).IsNull());
        const bool failedOpening = server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        CHECK(watch.Look());
        waitedLate += !watch.roster.isComplete && watch.roster.waitingLevels == 0 ? 1 : 0;
        server.Send();
        (void)watch.Look();
        CHECK(watch.roster.waitingLevels == 1 && watch.roster.isComplete);

        REQUIRE(server.world->DestroyActor(first));
        server.Frame(); // 자리가 난다. 아는 연결이 없어 기다리지 않는다
        server.failing.FailOnAttempt(attempt);
        server.Send();
        const bool failedSending = server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        (void)watch.Look();
        unfinished += !watch.roster.isComplete && watch.roster.waitingLevels == 0 ? 1 : 0;
        for (uint32 step = 0; step < 4; ++step) {
            server.Send();
            (void)watch.Look();
        }

        CHECK(watch.roster.levels.Size() == 1 && watch.roster.waitingLevels == 0);
        CHECK(watch.roster.isComplete);
        failed = failedOpening || failedSending;
    }

    CHECK(waitedLate != 0);
    CHECK(unfinished != 0);
}

// 메모리가 없어 등록하지 못한 사이에 같은 레벨이 먼저 등록되면, 거절하는 것은 그 뒤의 패스다.
TEST(NetWorldLevelList_RefusalIsToldLate) {
    uint32 refusedLate = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 400);
        LevelLink link;
        link.Settle();
        Watch watch(*link.server.replication);
        (void)watch.Look();
        SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
        link.server.failing.FailOnAttempt(attempt);
        REQUIRE(!again.Open(link.Server(), link.server.types).IsNull());
        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        (void)watch.Look();
        REQUIRE(!link.OpenServer().IsNull());
        (void)watch.Look();
        const bool wasComplete = watch.roster.isComplete;
        link.server.Send();
        const bool hasChanged = watch.Look();
        refusedLate += !wasComplete && hasChanged ? 1 : 0;
        for (uint32 step = 0; step < 4; ++step) {
            link.server.Send();
            (void)watch.Look();
        }

        CHECK(watch.roster.levels.Size() == 1 && watch.roster.isComplete);
        CHECK(watch.roster.waitingLevels == 0);
    }

    CHECK(refusedLate != 0);
}

// 등록이 메모리 때문에 멈춘 동안은 다 됐다고 하지 않는다. 이으면 다시 알린다.
TEST(NetWorldLevelList_UnfinishedLevelsAreTold) {
    bool failed = true;
    uint32 unfinished = 0;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 400);
        LevelLink link;
        link.Settle();
        Watch watch(*link.server.replication);
        (void)watch.Look();
        link.server.failing.FailOnAttempt(attempt);
        (void)link.OpenServer();
        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        CHECK(watch.Look());
        const bool isPublished = link.server.Server().Levels().PublishedCount() == 1;
        CHECK(watch.roster.levels.Size() == (isPublished ? 1u : 0u));
        CHECK(watch.roster.isComplete == isPublished);
        unfinished += isPublished ? 0 : 1;
        for (uint32 step = 0; step < 4; ++step) {
            link.server.Send();
            (void)watch.Look();
        }

        CHECK(watch.roster.isComplete && watch.roster.levels.Size() == 1);
    }

    CHECK(unfinished > 3);
}

// 읽을 메모리가 없으면 바뀐 채로 남아 다음에 다시 읽는다.
TEST(NetWorldLevelList_FailedReadsStayChanged) {
    bool failed = true;
    uint64 attempt = 0;
    while (failed) {
        REQUIRE(++attempt < 50);
        LevelLink link;
        link.Settle();
        REQUIRE(!link.OpenServer().IsNull());
        NetWorldReplication& replication = *link.server.replication;
        NetLevelRoster roster;
        link.server.failing.FailOnAttempt(attempt);
        auto listed = replication.TryListLevels(roster);
        link.server.failing.DisableFailure();
        failed = !listed;
        CHECK(listed || listed.Error() == ErrorCode::OutOfMemory);
        CHECK(replication.HaveLevelsChanged() == failed);
        REQUIRE(replication.TryListLevels(roster));
        CHECK(roster.levels.Size() == 1 && roster.isComplete);
    }

    CHECK(attempt > 1);
}

} // namespace rocks::net::test::net_world_level_list_tests_file
