#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 객체를 받을 연결을 한꺼번에 바꾸는 시험이다(NetServerReplication::SetAudience, CopyAudience).
namespace rocks::net::test {
namespace net_replication_audience_tests_file {

using namespace reflection_fixture;

constexpr usize ClientCount = 2;
// 필터 둘, 남길지 둘, 소유 연결 셋(없음과 두 연결), 그룹 셋(없음, 첫 연결만, 둘 다)이다.
constexpr uint32 AudienceCount = 2 * 2 * 3 * 3;

struct AudienceScene {
    AudienceScene() noexcept {
        for (uint32& connection : connections) {
            auto added = server.replication.AddConnection(0);
            REQUIRE(added);
            connection = added.Value();
        }

        for (NetGroupId& group : groups) {
            auto added = server.replication.AddGroup(&group == &groups[0] ? "First" : "Both");
            REQUIRE(added);
            group = added.Value();
        }

        REQUIRE(server.replication.SetGroupMember(groups[0], connections[0], true));
        REQUIRE(server.replication.SetGroupMember(groups[1], connections[0], true));
        REQUIRE(server.replication.SetGroupMember(groups[1], connections[1], true));
    }

    NetObjectId Add(const NetObjectAudience& audience) noexcept {
        roots[rootCount] = server.Make<ReplicatedWriter>();
        auto id = server.replication.Register({.root = roots[rootCount++].Handle(),
                                               .filter = audience.filter,
                                               .keepWhenOutOfScope = audience.keepWhenOutOfScope,
                                               .owner = audience.owner,
                                               .group = audience.group},
                                              server.context);
        CHECK(id);
        return id ? id.Value() : NetObjectId{};
    }

    NetObjectAudience At(uint32 number) const noexcept {
        NetObjectAudience audience;
        audience.filter = number % 2 == 0 ? NetObjectFilter::Always : NetObjectFilter::OwnerOnly;
        audience.keepWhenOutOfScope = number / 2 % 2 != 0;
        const uint32 owner = number / 4 % 3;
        const uint32 group = number / 12;
        audience.owner = owner == 0 ? 0 : connections[owner - 1];
        audience.group = group == 0 ? NetGroupId{} : groups[group - 1];
        return audience;
    }

    bool Receives(const NetObjectAudience& audience, usize client) const noexcept {
        const bool filtered =
            audience.filter == NetObjectFilter::Always || audience.owner == connections[client];
        return filtered && (audience.group.IsNull() || audience.group == groups[1] ||
                            (audience.group == groups[0] && client == 0));
    }

    void Send() noexcept {
        server.Pass();
        for (usize index = 0; index < ClientCount; ++index) {
            (void)Deliver(server, clients[index], connections[index]);
        }
    }

    ReplicationTypes types;
    ServerSide server{types};
    ClientSide clients[ClientCount] = {ClientSide(types), ClientSide(types)};
    uint32 connections[ClientCount]{};
    NetGroupId groups[2];
    RootRef<ReplicatedWriter> roots[2];
    usize rootCount = 0;
};

bool Differs(const NetObjectAudience& left, const NetObjectAudience& right) noexcept {
    return left.filter != right.filter || left.keepWhenOutOfScope != right.keepWhenOutOfScope ||
           left.owner != right.owner || !(left.group == right.group);
}

// 어느 것에서 어느 것으로 바꿔도 계속 받는 연결의 객체는 그대로고, 나간 연결은 새 설정대로 없애거나
// 남긴다.
TEST(NetReplication_AudienceChangesAtOnce) {
    for (uint32 from = 0; from < AudienceCount; ++from) {
        for (uint32 to = 0; to < AudienceCount; ++to) {
            AudienceScene scene;
            const NetObjectAudience before = scene.At(from);
            const NetObjectAudience after = scene.At(to);
            const NetObjectId id = scene.Add(before);
            scene.Send();
            const bool copies = (from + to) % 2 == 0;
            auto changed = copies ? scene.server.replication.CopyAudience(id, scene.Add(after))
                                  : scene.server.replication.SetAudience(id, after);
            bool passed = changed && changed.Value() == Differs(before, after);
            for (usize index = 0; index < ClientCount; ++index) {
                const bool had = scene.Receives(before, index);
                const NetRecordState expected =
                    scene.Receives(after, index)
                        ? (had ? NetRecordState::Present : NetRecordState::Creating)
                    : !had                     ? NetRecordState::None
                    : after.keepWhenOutOfScope ? NetRecordState::Paused
                                               : NetRecordState::Destroying;
                passed = passed && scene.server.replication.RecordState(scene.connections[index],
                                                                        id) == expected;
            }

            scene.Send();
            for (usize index = 0; index < ClientCount; ++index) {
                const bool had = scene.Receives(before, index);
                const bool has = scene.Receives(after, index);
                const ClientSide& client = scene.clients[index];
                const bool stays = has || (had && after.keepWhenOutOfScope);
                passed = passed && client.replication.Find(id).IsNull() != stays &&
                         client.host.destroyed == (had && !stays ? 1u : 0u);
            }

            // 같은 것으로는 아무것도 바뀌지 않는다.
            auto again = scene.server.replication.SetAudience(id, after);
            passed = passed && again && !again.Value() &&
                     scene.server.replication.OwnerOf(id) == after.owner;
            if (!passed) {
                printf("  from %u to %u\n", from, to);
                CHECK(false);
            }
        }
    }
}

// 받는 연결을 정하는 것이 바뀐 객체는 어느 함수로 바꿨든 한 번씩 나온다. 새로 등록한 것과, 같은
// 값을 준 것과, 그사이 등록이 풀린 것은 나오지 않는다.
TEST(NetReplication_AudienceChangesAreTold) {
    AudienceScene scene;
    NetServerReplication& server = scene.server.replication;
    const NetObjectId first = scene.Add({});
    const NetObjectId second = scene.Add({});
    REQUIRE(first.Index() < second.Index());
    CHECK(server.TakeAudienceChanged().IsNull());
    const auto tells = [&](NetObjectId id, auto&& change) noexcept {
        for (const bool again : {false, true}) {
            const uint64 marks = server.AudienceMarks();
            change();
            // 두 번째는 같은 값이다.
            CHECK((server.AudienceMarks() == marks) == again);
            const NetObjectId told = server.TakeAudienceChanged();
            CHECK((again ? told.IsNull() : told == id));
            CHECK(server.TakeAudienceChanged().IsNull());
        }
    };
    tells(first, [&]() noexcept { CHECK(server.SetOwner(first, scene.connections[0])); });
    tells(first, [&]() noexcept { CHECK(server.SetObjectGroup(first, scene.groups[1])); });
    tells(first, [&]() noexcept { CHECK(server.SetObjectFilterData(first, 7)); });
    tells(first,
          [&]() noexcept { CHECK(server.SetFilter(first, NetObjectFilter::OwnerOnly, true)); });
    tells(second, [&]() noexcept { CHECK(server.SetAudience(second, scene.At(5))); });
    tells(second, [&]() noexcept { CHECK(server.CopyAudience(second, first)); });
    for (const NetObjectId id : {first, second}) {
        tells(id, [&]() noexcept { CHECK(server.SetFilter(id, NetObjectFilter::Custom, false)); });
    }

    // 값이 같아야 판정을 빌린다.
    CHECK((server.SetObjectFilterData(first, 3) && server.SetObjectFilterData(second, 3)));
    CHECK((server.SetOwner(second, scene.connections[1])));
    while (!server.TakeAudienceChanged().IsNull()) {
    }

    tells(second, [&]() noexcept { (void)server.FollowJudgement(second, first); });
    CHECK(server.JudgeOf(second) == first);

    // 꺼내는 도중에 앞의 것이 다시 바뀌어도 잃지 않는다.
    CHECK((server.SetObjectFilterData(first, 4) && server.SetObjectFilterData(second, 4)));
    CHECK(server.TakeAudienceChanged() == first);
    CHECK(server.SetObjectFilterData(first, 5));
    uint32 told = 0;
    for (NetObjectId id = server.TakeAudienceChanged(); !id.IsNull();
         id = server.TakeAudienceChanged()) {
        CHECK((id == first || id == second));
        told += id == first ? 1 : 16;
    }

    CHECK(told == 17);

    // 연결이 떠나면 그것이 소유하던 것만 나온다.
    server.RemoveConnection(scene.connections[1]);
    CHECK((server.TakeAudienceChanged() == second && server.TakeAudienceChanged().IsNull()));
    CHECK(server.OwnerOf(second) == 0);

    CHECK((server.SetObjectFilterData(first, 6) && server.SetObjectFilterData(second, 6)));
    server.Unregister(first);
    CHECK((server.TakeAudienceChanged() == second && server.TakeAudienceChanged().IsNull()));
}

// 멀리 떨어진 번호도 저마다 나온다. 다 꺼내기 전에 앞쪽을 다시 바꾼 것도 그렇다.
TEST(NetReplication_AudienceChangesReachEveryWord) {
    ReplicationTypes types;
    ServerSide server(types);
    constexpr uint32 Count = 200;
    RootRef<ReplicatedWriter> roots[Count];
    NetObjectId ids[Count];
    for (uint32 index = 0; index < Count; ++index) {
        roots[index] = server.Make<ReplicatedWriter>();
        auto added = server.replication.Register({.root = roots[index].Handle()}, server.context);
        REQUIRE(added);
        ids[index] = added.Value();
    }

    for (uint32 index = 0; index < Count; index += 3) {
        REQUIRE(server.replication.SetObjectFilterData(ids[index], 1));
    }

    uint32 told = 0;
    for (NetObjectId id = server.replication.TakeAudienceChanged(); !id.IsNull();
         id = server.replication.TakeAudienceChanged()) {
        if (told == 0) {
            CHECK(id == ids[0]);
        } else if (told == 50) {
            REQUIRE(server.replication.SetObjectFilterData(ids[1], 1)); // 지나온 자리다
        }

        ++told;
    }

    CHECK(told == (Count + 2) / 3 + 1);
}

// 없는 연결과 그룹은 거절하고, 메모리가 없으면 바꾸지 않는다. 놓은 그룹은 지울 수 있다.
TEST(NetReplication_AudienceFailuresChangeNothing) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    {
        AudienceScene scene;
        NetServerReplication& replication = scene.server.replication;
        const NetObjectId id = scene.Add({});
        const NetObjectId gone = scene.Add({});
        replication.Unregister(gone);
        scene.Send();
        const auto refused = [&](NetObjectId object, const NetObjectAudience& audience) noexcept {
            auto set = replication.SetAudience(object, audience);
            return !set && set.Error() == ErrorCode::InvalidArgument;
        };
        CHECK(refused(gone, {}));
        CHECK(refused(id, {.owner = 9}));
        auto removed = replication.AddGroup("Removed");
        REQUIRE((removed && replication.RemoveGroup(removed.Value())));
        CHECK(refused(id, {.group = removed.Value()}));
        auto copied = replication.CopyAudience(id, gone);
        CHECK((!copied && copied.Error() == ErrorCode::InvalidArgument));

        const NetObjectAudience hidden{.filter = NetObjectFilter::OwnerOnly,
                                       .owner = scene.connections[0],
                                       .group = scene.groups[0]};
        uint32 failures = 0;
        for (uint32 number = 1;; ++number) {
            REQUIRE(number < 60);
            failing.FailOnAttempt(number);
            auto set = replication.SetAudience(id, hidden);
            failing.DisableFailure();
            if (set) {
                CHECK(set.Value());
                break;
            }

            ++failures;
            CHECK(set.Error() == ErrorCode::OutOfMemory);
            CHECK(replication.OwnerOf(id) == 0);
            for (const uint32 connection : scene.connections) {
                CHECK(replication.RecordState(connection, id) == NetRecordState::Present);
            }
        }

        CHECK(failures != 0);
        CHECK(!replication.RemoveGroup(scene.groups[0]));
        REQUIRE(replication.SetAudience(id, {}));
        CHECK(replication.RemoveGroup(scene.groups[0]));
        for (ClientSide& client : scene.clients) {
            client.replication.Clear(client.context);
        }
    }
}

} // namespace net_replication_audience_tests_file
} // namespace rocks::net::test
