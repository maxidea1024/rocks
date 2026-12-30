#include "NetSendLineTestSupport.h"
#include "NetServerFilterTestSupport.h"
#include "NetServerWhyTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 연결의 범위에 들고 난 것과 그 수다(Docs/Design/GameNetworking 7.31절). 셀 때문에 난 것은
// NetServerCellTests.cpp에 있다.
namespace rocks::net::test {
namespace net_server_scope_tests_file {

using namespace server_interest;
using server_filter::FilterBed;
using server_filter::Rule;
using server_filter::TestFilter;

// 가장 새것이 이것인지다. 방금 끝난 패스의 것이다.
bool IsLast(InterestBed& scene, NetObjectId id, bool entered, NetScopeCause cause,
            uint32 at = 0) noexcept {
    const NetScopeHistory* history = scene.Server().ScopeHistoryOf(scene.bed.Connection(at));
    if (history == nullptr || history->Count() == 0) {
        return false;
    }

    const NetScopeChange& last = history->At(0);
    return last.object == id && last.entered == entered && last.cause == cause &&
           last.pass == scene.Server().Revision();
}

// 지금까지 들고 난 수다.
bool Counted(InterestBed& scene, uint64 entered, uint64 left, uint32 at = 0) noexcept {
    const NetLinkCounts counts = scene.Server().LinkCounts(scene.bed.Connection(at));
    const NetScopeHistory* history = scene.Server().ScopeHistoryOf(scene.bed.Connection(at));
    const uint64 total = entered + left;
    return counts.entered == entered && counts.left == left && history != nullptr &&
           history->Count() ==
               (total < NetScopeHistory::Capacity ? total : NetScopeHistory::Capacity);
}

// 멈추는 것도 난 것이고, 돌아오면 든 것이다. 떠나는 동안에는 아직 받는 중이다.
TEST(NetServerScope_MovesAreWritten) {
    for (const bool keeps : {false, true}) {
        ReplicationTypes types;
        InterestBed scene(types);
        const auto object = scene.Spawn(0.0);
        scene.SetFilter(object.id, NetObjectFilter::Spatial, keeps);
        scene.Sync(2);
        CHECK((scene.Has(object.id, 0) && Counted(scene, 0, 0, 0) && Counted(scene, 0, 0, 1)));
        for (uint32 round = 1; round <= 3; ++round) {
            scene.Place(object.id, Away);
            scene.Sync();
            CHECK(IsLast(scene, object.id, true, NetScopeCause::Judged, 1));
            CHECK((Counted(scene, round - 1, round - 1) && Counted(scene, round, round - 1, 1)));
            scene.Sync(2);
            CHECK(IsLast(scene, object.id, false, NetScopeCause::Judged));
            scene.Sync(2);
            CHECK((Counted(scene, round - 1, round) && Counted(scene, round, round - 1, 1)));
            scene.Place(object.id, 0.0);
            scene.Sync();
            CHECK(IsLast(scene, object.id, true, NetScopeCause::Judged));
            scene.Sync(4);
            CHECK((Counted(scene, round, round) && Counted(scene, round, round, 1)));
        }
    }
}

// 소유자와 필터의 종류와 그룹은 그 자리에서 든다. 이미 받지 않는 것에서 다시 빼도 적지 않는다.
TEST(NetServerScope_GatesAreWritten) {
    for (const bool keeps : {false, true}) {
        ReplicationTypes types;
        InterestBed scene(types);
        const auto object = scene.bed.Add({.keep = keeps});
        scene.Sync(2);
        const uint32 first = scene.bed.Connection(0);
        scene.SetFilter(object.id, NetObjectFilter::OwnerOnly, keeps);
        CHECK(IsLast(scene, object.id, false, NetScopeCause::Gates));
        CHECK((Counted(scene, 0, 1) && Counted(scene, 0, 1, 1)));
        REQUIRE(scene.Server().SetOwner(object.id, first));
        CHECK((IsLast(scene, object.id, true, NetScopeCause::Gates) && Counted(scene, 0, 1, 1)));
        REQUIRE(scene.Server().SetOwner(object.id, 0));
        REQUIRE(scene.Server().SetOwner(object.id, scene.bed.Connection(1)));
        CHECK((Counted(scene, 1, 2) && Counted(scene, 1, 1, 1)));

        const auto group = scene.Server().AddGroup("Red");
        REQUIRE(group);
        REQUIRE(scene.Server().SetObjectGroup(object.id, group.Value()));
        CHECK((Counted(scene, 1, 2) && Counted(scene, 1, 2, 1)));
        scene.SetFilter(object.id, NetObjectFilter::Always, keeps);
        CHECK((Counted(scene, 1, 2) && Counted(scene, 1, 2, 1)));
        REQUIRE(scene.Server().SetGroupMember(group.Value(), first, true));
        CHECK((IsLast(scene, object.id, true, NetScopeCause::Gates) && Counted(scene, 1, 2, 1)));
        scene.Sync(3);
        CHECK((Counted(scene, 2, 2) && Counted(scene, 1, 2, 1)));
    }
}

TEST(NetServerScope_FiltersAreWritten) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    const TestFilter team(Rule::Team);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    const auto object = scene.SpawnCustom("Team", 1);
    scene.Sync(2);
    CHECK((scene.Has(object.id) && Counted(scene, 0, 0)));
    for (uint32 round = 1; round <= 2; ++round) {
        scene.SetData(object.id, 2);
        scene.Sync();
        CHECK(IsLast(scene, object.id, false, NetScopeCause::Filter));
        scene.SetTeam(0, 2);
        scene.Sync();
        CHECK((IsLast(scene, object.id, true, NetScopeCause::Filter)));
        scene.SetTeam(0, 1);
        scene.SetData(object.id, 1);
        scene.Sync();
        CHECK(Counted(scene, round, round));
    }
}

// 등록과 접속 때문에 든 것, 끝나서 난 것은 움직임이 아니다. 떠나는 중에 끝난 것도 같다.
TEST(NetServerScope_StartsAndEndsAreNotWritten) {
    ReplicationTypes types;
    InterestBed scene(types);
    scene.Sync();
    const auto always = scene.bed.Add();
    const auto near = scene.Spawn(0.0);
    const auto leaving = scene.Spawn(0.0);
    scene.Sync(2);
    auto late = scene.Server().AddConnection(0);
    REQUIRE(late);
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    scene.Interest().SetViews(late.Value(), views);
    scene.Sync();
    CHECK(scene.Server().LinkCounts(late.Value()).unsentPasses == 1); // 접속하기 앞은 세지 않는다
    CHECK(scene.Server().RecordState(late.Value(), near.id) == NetRecordState::Creating);
    CHECK((scene.Server().ScopeHistoryOf(late.Value())->Count() == 0 &&
           scene.Server().LinkCounts(late.Value()).entered == 0));
    // 첫 판정 뒤에는 이 연결의 것도 적는다.
    scene.SetFilter(always.id, NetObjectFilter::OwnerOnly);
    CHECK(scene.Server().LinkCounts(late.Value()).left == 1);

    scene.Place(leaving.id, Away);
    scene.Sync();
    CHECK(scene.Interest().IsLeaving(scene.bed.Connection(0), leaving.id.Index()));
    CHECK((Counted(scene, 0, 1) && Counted(scene, 1, 1, 1)));
    scene.Server().Unregister(near.id);
    scene.Server().Unregister(leaving.id);
    scene.Sync(5);
    CHECK((scene.State(near.id) == NetRecordState::None &&
           scene.State(leaving.id) == NetRecordState::None));
    CHECK((Counted(scene, 0, 1) && Counted(scene, 1, 1, 1)));
    CHECK(scene.Server().LinkCounts(late.Value()).left == 1);

    // 연결을 빼고 그 번호를 다시 쓰면 처음부터다.
    scene.Server().RemoveConnection(late.Value());
    CHECK((scene.Server().ScopeHistoryOf(late.Value()) == nullptr &&
           scene.Server().LinkCounts(late.Value()).left == 0));
    auto again = scene.Server().AddConnection(0);
    REQUIRE((again && again.Value() == late.Value()));
    CHECK((scene.Server().ScopeHistoryOf(again.Value())->Count() == 0 &&
           scene.Server().LinkCounts(again.Value()).left == 0));
}

// 가득 차면 묵은 것부터 덮고 차례는 그대로다.
TEST(NetServerScope_TheNewestAreKept) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto object = scene.bed.Add();
    const auto other = scene.bed.Add();
    scene.Sync(2);
    constexpr uint32 Changes = NetScopeHistory::Capacity + 45;
    for (uint32 change = 0; change < Changes; ++change) {
        // 셋에 한 번은 다른 객체다.
        const NetObjectId id = change % 6 < 2 ? other.id : object.id;
        const bool shows = change % 2 != 0;
        scene.SetFilter(id, shows ? NetObjectFilter::Always : NetObjectFilter::OwnerOnly);
    }

    CHECK(Counted(scene, Changes / 2, Changes - Changes / 2));
    const NetScopeHistory* history = scene.Server().ScopeHistoryOf(scene.bed.Connection());
    REQUIRE((history != nullptr && history->Count() == NetScopeHistory::Capacity));
    for (uint32 age = 0; age < history->Count(); ++age) {
        const uint32 change = Changes - 1 - age;
        const NetScopeChange& kept = history->At(age);
        CHECK((kept.object == (change % 6 < 2 ? other.id : object.id) &&
               kept.entered == (change % 2 != 0)));
    }

    scene.Sync(3);
}

// 받는 중인 것과 떠나는 중인 것의 수다. 연결의 수만큼의 패스 안에 맞는다.
TEST(NetServerScope_ReceivedObjectsAreCounted) {
    ReplicationTypes types;
    InterestBed scene(types, 3);
    scene.Interest().SetSettings({.leaveDelayMs = 1'000});
    Array<InterestBed::Object> objects(types.allocator);
    for (uint32 number = 0; number < 12; ++number) {
        CHECK(objects.TryPushBack(scene.Spawn(number < 7 ? 0.0 : Away)));
    }

    const auto mute = scene.bed.Add({.keep = true});
    const auto agree = [&](uint32 at, uint32 received, uint32 leaving) noexcept {
        const NetLinkCounts counts = scene.Server().LinkCounts(scene.bed.Connection(at));
        return counts.scope == received && counts.leaving == leaving;
    };
    scene.Sync(4);
    CHECK((agree(0, 8, 0) && agree(1, 6, 0) && agree(2, 6, 0)));
    for (uint32 number = 0; number < 4; ++number) {
        scene.Place(objects[number].id, Away);
    }

    scene.SetFilter(mute.id, NetObjectFilter::OwnerOnly, true); // 멈춘 것은 세지 않는다
    scene.Sync(3);
    CHECK((agree(0, 7, 4) && agree(1, 9, 0) && agree(2, 9, 0)));
    // 끝내는 중인 것은 떠나는 중이어도 세지 않는다.
    scene.Server().Unregister(objects[0].id);
    scene.Server().Unregister(objects[6].id);
    scene.Sync(3);
    CHECK((agree(0, 5, 3) && agree(1, 8, 0) && agree(2, 8, 0)));
    scene.Sync(10);
    CHECK((agree(0, 2, 0) && agree(1, 8, 0)));
    for (const uint32 wrong : {0u, 9u}) {
        const NetLinkCounts none = scene.Server().LinkCounts(wrong);
        CHECK((none.scope == 0 && none.entered == 0 && none.pending == 0));
        CHECK(scene.Server().ScopeHistoryOf(wrong) == nullptr);
    }
}

// 만들라고 보낸 뒤 확인이 오기 앞에 끝낸 것은 마지막 값까지 받지만, 받는 중인 것으로 세지 않는다.
TEST(NetServerScope_StoppingObjectsAreNotCounted) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    const auto scope = [&]() noexcept {
        return bed.server.replication.LinkCounts(bed.Connection()).scope;
    };
    TestPacket packet;
    bed.Pass();
    bed.Write(packet);
    CHECK(scope() == 1);
    bed.server.replication.StopReplication(object.id, bed.server.context);
    bed.Pass();
    CHECK(scope() == 0);
    CHECK(bed.server.replication.RecordState(bed.Connection(), object.id) ==
          NetRecordState::Creating);
    bed.Resolve(packet, true);
    for (uint32 pass = 0; pass < 4; ++pass) {
        (void)bed.Sync();
        CHECK(scope() == 0);
    }
}

struct OpenGates final : NetInterestGates {
    bool IsOpen(uint32, uint32) const noexcept override {
        return true;
    }

    bool HasCells(uint32, uint32, bool) const noexcept override {
        return true;
    }
};

// 레코드가 범위와 어긋나면 드러난다. 판정만 하고 반영하지 않아 어긋나게 한다.
TEST(NetServerScope_MismatchesAreSeen) {
    for (const bool keeps : {false, true}) {
        ReplicationTypes types;
        InterestBed scene(types);
        scene.Interest().SetSettings({.leaveDelayMs = 0});
        const auto object = scene.Spawn(0.0);
        scene.SetFilter(object.id, NetObjectFilter::Spatial, keeps);
        scene.Sync(2);
        const uint32 here = scene.bed.Connection(0);
        const uint32 there = scene.bed.Connection(1);
        const auto matches = [&](uint32 connection) noexcept {
            return scene.Server().MatchesScope(connection, object.id);
        };
        CHECK((matches(here) && matches(there)));
        scene.Place(object.id, Away);
        CHECK((matches(here) && matches(there)));
        scene.Interest().Judge({.nowMs = 1'000'000, .tickMs = 100.0}, OpenGates());
        CHECK((!matches(here) && !matches(there)));
        // 옛 번호는 그 자리의 지금 객체를 묻지 않는다.
        const NetObjectId stale(object.id.Index(), static_cast<uint8>(object.id.Generation() + 1));
        CHECK(scene.Server().MatchesScope(here, stale));
        scene.Sync();
        CHECK((matches(here) && matches(there)));
        scene.Sync(3);
        // 받는 쪽이 갖고 있어도 멈춘 것은 받는 중이 아니다.
        scene.Place(object.id, 0.0);
        scene.Interest().Judge({.nowMs = 2'000'000, .tickMs = 100.0}, OpenGates());
        CHECK((!matches(here) && !matches(there)));
        scene.Sync();
        CHECK((matches(here) && matches(there)));

        // 끝내는 중인 것과 없는 것은 언제나 맞는다.
        scene.Place(object.id, Away);
        scene.Server().Unregister(object.id);
        CHECK((matches(here) && matches(there) && matches(0) && matches(9)));
        CHECK(scene.Server().MatchesScope(here, NetObjectId{}));
        scene.Sync(4);
        CHECK((matches(here) && matches(there)));
    }
}

// 레벨에 놓인 것은 번호가 도착할 때까지 받지 않아도 맞는다.
TEST(NetServerScope_PlacedObjectsWaitForTheirLevel) {
    ReplicationTypes types;
    SpatialLevel level(types);
    NetServerReplication& server = level.rig.server.replication;
    const auto matches = [&]() noexcept {
        bool isSame = true;
        for (const NetObjectId id : level.ids) {
            isSame = isSame && server.MatchesScope(level.rig.connection, id);
        }

        return isSame;
    };
    const auto state = [&](uint32 member) noexcept {
        return server.RecordState(level.rig.connection, level.ids[member]);
    };
    for (uint32 pass = 0; pass < 3; ++pass) {
        level.rig.Exchange(1);
        CHECK((matches() && state(0) == NetRecordState::None));
    }

    const uint32 serial = level.rig.Load(1);
    level.rig.Report();
    while (level.rig.HearReport()) {
    }

    // 번호가 가는 중이다.
    level.rig.Speak();
    level.rig.Speak();
    CHECK((matches() && state(0) == NetRecordState::Binding));
    for (uint32 pass = 0; pass < 4; ++pass) {
        level.rig.Exchange(1);
        CHECK(matches());
    }

    CHECK((state(0) == NetRecordState::Present && state(3) == NetRecordState::Paused));
    // 번호가 열리고 닫혀 들고 난 것은 적지 않는다.
    level.rig.Unload(serial);
    for (uint32 pass = 0; pass < 4; ++pass) {
        level.rig.Exchange(1);
        CHECK(matches());
    }

    const NetLinkCounts counts = server.LinkCounts(level.rig.connection);
    CHECK((counts.entered == 0 && counts.left == 0));
}

// 순서를 정한 것이 몇 패스 앞인지와, 그때 차례가 온 것이다. 한 패스에 다시 정해도 처음 것이다.
TEST(NetServerScope_QueuesAreCountedOncePerPass) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    Array<RpcEventBed::Object> objects(types.allocator);
    for (uint32 number = 0; number < 5; ++number) {
        CHECK(objects.TryPushBack(bed.Add()));
    }

    // 셋은 네 패스에 한 번이다.
    for (uint32 number = 0; number < 3; ++number) {
        REQUIRE(bed.server.replication.SetSchedule(objects[number].id, {.minInterval = 4}));
    }

    (void)bed.Sync();
    const auto counts = [&](uint32 at) noexcept {
        return bed.server.replication.LinkCounts(bed.Connection(at));
    };
    int32 score = 0;
    const auto touch = [&]() noexcept {
        for (const RpcEventBed::Object& object : objects) {
            bed.Server(object).score = ++score;
            bed.server.Mark(object.root.Handle(), "score");
        }
    };
    const auto exchange = [&](uint32 at) noexcept {
        TestPacket packet;
        bed.Write(packet, at);
        const bool isSent = packet.bytes != 0;
        if (isSent) {
            CHECK(bed.Read(packet, at) == ErrorCode::None);
            bed.Resolve(packet, true, at);
        }

        return isSent;
    };
    uint64 skipped[2] = {counts(0).skipped, counts(1).skipped};
    uint32 slowest = 0;
    uint64 most = 0;
    for (uint32 pass = 0; pass < 12; ++pass) {
        touch();
        bed.Pass();
        CHECK((counts(0).unsentPasses == 1 && counts(1).unsentPasses == 1)); // 보내기 앞이다
        for (const uint32 at : {0u, 1u}) {
            (void)exchange(at);
        }

        const NetLinkCounts first[2] = {counts(0), counts(1)};
        CHECK((first[0].unsentPasses == 0 && first[1].unsentPasses == 0));
        // 다른 연결의 것을 쓴 뒤라 순서를 다시 정한다.
        for (const uint32 at : {0u, 1u, 0u}) {
            (void)exchange(at);
        }

        for (const uint32 at : {0u, 1u}) {
            const NetLinkCounts now = counts(at);
            CHECK((now.skipped == first[at].skipped && now.pending == first[at].pending));
            CHECK((now.pending >= 2 && now.pending + (now.skipped - skipped[at]) == 5));
            most = now.skipped - skipped[at] > most ? now.skipped - skipped[at] : most;
            skipped[at] = now.skipped;
            slowest = now.longestWait > slowest ? now.longestWait : slowest;
        }
    }

    CHECK((most >= 1 && slowest >= 1));
    // 보내지 못하는 동안 옛 수가 남고, 몇 패스 묵었는지로 안다.
    const uint32 pending = counts(0).pending;
    for (uint32 pass = 0; pass < 5; ++pass) {
        touch();
        bed.Pass();
        CHECK((counts(0).unsentPasses == pass + 1 && counts(0).pending == pending));
        (void)exchange(1);
        CHECK(counts(1).unsentPasses == 0);
    }

    (void)exchange(0);
    const uint32 waited = counts(0).longestWait;
    CHECK((waited >= 4 && counts(0).unsentPasses == 0));
    // 오래 기다린 것이 나가면 앞의 수가 남지 않는다.
    for (uint32 pass = 0; pass < 8; ++pass) {
        touch();
        bed.Pass();
        (void)exchange(0);
        (void)exchange(1);
    }

    CHECK((counts(0).longestWait >= 1 && counts(0).longestWait < waited));
}

// 처음 상태를 아직 담지 못한 것은 보낼 수 없으므로 차례가 온 것으로 세지 않는다.
TEST(NetServerScope_UnreadObjectsAreNotDue) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto due = [&]() noexcept {
        return bed.server.replication.LinkCounts(bed.Connection()).pending;
    };
    bed.Pass();
    const auto object = bed.Add({.sync = false}); // 이 패스는 이미 상태를 읽었다
    TestPacket packet;
    bed.Write(packet);
    CHECK((packet.bytes == 0 && due() == 0));
    bed.Pass();
    bed.Write(packet);
    CHECK((packet.bytes != 0 && due() == 1));
    CHECK(bed.Read(packet) == ErrorCode::None);
    bed.Resolve(packet, true);
    CHECK(bed.server.replication.RecordState(bed.Connection(), object.id) ==
          NetRecordState::Present);
}

// 앞에서 들어가지 않던 것부터 실은 패킷만 센다.
TEST(NetServerScope_DeferredPacketsAreCounted) {
    ReplicationTypes types;
    for (const uint32 count : {1u, 3u}) {
        SendLine line(types);
        for (uint32 number = 0; number < count; ++number) {
            (void)line.Add({.bytes = 700});
        }

        line.Settle();
        const uint64 before = line.Server().LinkCounts(line.bed.Connection()).deferred;
        for (uint32 pass = 0; pass < 20; ++pass) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            line.Step();
        }

        const uint64 deferred = line.Server().LinkCounts(line.bed.Connection()).deferred - before;
        CHECK((count == 1 ? deferred == 0 : deferred >= 5 && deferred <= 20));

        // 미룬 것도 들어가지 않아 닫지 않은 패킷은 나가지 않는다.
        const uint64 sent = line.Server().LinkCounts(line.bed.Connection()).deferred;
        for (uint32 pass = 0; pass < 5; ++pass) {
            for (usize at = 0; at < line.Count(); ++at) {
                line.Touch(at);
            }

            TestPacket packet;
            line.bed.Pass();
            line.bed.Write(packet, 0, TestPacketBytes);
            CHECK(packet.bytes == 0);
        }

        CHECK(line.Server().LinkCounts(line.bed.Connection()).deferred == sent);
    }
}

// 미룬 것이 들지 않은 작은 패킷은 필수 객체로 시작했으므로 세지 않는다.
TEST(NetServerScope_PacketsWithoutTheDeferredAreNotCounted) {
    ReplicationTypes types;
    SendLine line(types);
    const usize small = line.Add({.required = NetRequired::All});
    for (uint32 number = 0; number < 3; ++number) {
        (void)line.Add({.bytes = 700});
    }

    line.Settle();
    const auto counted = [&]() noexcept {
        return line.Server().LinkCounts(line.bed.Connection()).deferred;
    };
    for (uint32 pass = 0; pass < 6; ++pass) {
        for (usize at = 0; at < line.Count(); ++at) {
            line.Touch(at);
        }

        line.Step();
    }

    const uint64 before = counted();
    CHECK(before != 0);
    for (uint32 pass = 0; pass < 8; ++pass) {
        line.Touch(small);
        line.bed.Pass();
        TestPacket packet;
        line.bed.Write(packet, 0, TestPacketBytes);
        CHECK(packet.bytes != 0);
        line.bed.Resolve(packet, false);
    }

    CHECK(counted() == before);
}

// 필수 객체도 간격을 지킨다. 넘긴 패스마다 한 번 센다.
TEST(NetServerScope_RequiredObjectsAreSkippedToo) {
    ReplicationTypes types;
    SendLine line(types);
    const usize paced = line.Add({.required = NetRequired::All, .schedule = {.minInterval = 4}});
    line.Settle();
    const auto counted = [&]() noexcept {
        return line.Server().LinkCounts(line.bed.Connection()).skipped;
    };
    uint32 sent = 0;
    for (uint32 pass = 0; pass < 12; ++pass) {
        const uint64 before = counted();
        line.Touch(paced);
        line.bed.Pass();
        TestPacket packet;
        line.bed.Write(packet);
        CHECK(counted() - before == (packet.bytes == 0 ? 1u : 0u));
        if (packet.bytes != 0) {
            ++sent;
            CHECK(line.bed.Read(packet) == ErrorCode::None);
            line.bed.Resolve(packet, true);
        }
    }

    CHECK((sent == 3 || sent == 4)); // 오래 쉬었으면 첫 패스가 바로 차례다
}

// 소유한 것은 필터가 거절해도 나가지 않으므로 떠나는 중이 아니다.
TEST(NetServerScope_OwnersDoNotLeave) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const TestFilter team(Rule::Team, 1, true);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    const uint32 here = scene.bed.Connection(0);
    const auto mine = scene.SpawnCustom("Team", 1, 0.0, 0);
    const auto other = scene.SpawnCustom("Team", 1);
    scene.Sync(2);
    scene.SetData(mine.id, 2);
    scene.SetData(other.id, 2);
    scene.Sync();
    CHECK(scene.Server().LinkCounts(here).leaving == 1);
    CHECK(why.Says(mine.id, here, "  filter       Custom \"Team\": refused, asked again"));
    CHECK(why.Says(mine.id, here, "  => in scope: owned\n"));
    CHECK(why.Says(other.id, here, "\"Team\": refused, but kept by the leave delay, "));
    scene.Sync(4);
    CHECK((scene.Server().LinkCounts(here).leaving == 0 && scene.Has(mine.id)));
    CHECK(!scene.Has(other.id));
}

// 등록을 없애서 나간 것은 필터가 답한 것이 아니다.
TEST(NetServerScope_RemovedFiltersAreWritten) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    const TestFilter team(Rule::Team);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    const auto object = scene.SpawnCustom("Team", 1);
    scene.Sync(2);
    CHECK(scene.Has(object.id));
    scene.Remove("Team");
    scene.Sync();
    CHECK(IsLast(scene, object.id, false, NetScopeCause::NoFilter));
}

// 고리를 잡지 못하면 연결도 더하지 않는다.
TEST(NetServerScope_FailedConnectionsLeaveNothing) {
    ReplicationTypes types;
    rocks::test::NFailAllocator failing(NetAllocator());
    bool isAdded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200 && !isAdded; ++attempt) {
        InterestBed scene(types, 1);
        const auto object = scene.Spawn(0.0);
        scene.Sync();
        const ScopedNetAllocatorOverride memory(failing);
        failing.FailOnAttempt(attempt);
        auto added = scene.Server().AddConnection(0);
        failing.DisableFailure();
        isAdded = added.IsOk();
        failures += isAdded ? 0 : 1;
        CHECK((isAdded || added.Error() == ErrorCode::OutOfMemory));
        scene.Sync(2);
        CHECK(scene.Has(object.id));
        if (isAdded) {
            CHECK(scene.Server().ScopeHistoryOf(added.Value())->Count() == 0);
        }
    }

    CHECK((isAdded && failures >= 3));
}

} // namespace net_server_scope_tests_file
} // namespace rocks::net::test
