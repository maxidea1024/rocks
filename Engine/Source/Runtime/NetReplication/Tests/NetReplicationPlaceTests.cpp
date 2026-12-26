#include "NetPlaceTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>

// 새 객체를 부모부터 끝내고 받은 자리로 옮기는 순서의 시험이다(Docs/Design/GameNetworking
// 6.32·6.36절). 막힌 것, 고리, 이쪽 게임이 끼어든 것을 본다. 떼어 내는 것은
// NetReplicationPlaceReleaseTests가 본다.
namespace rocks::net::test {
namespace net_replication_place_tests_file {

using namespace reflection_fixture;

// 이쪽에서 만들지 못해 버린 객체를 하나 둔다. 거기에 붙는 것은 끝내 자리를 잡지 못한다.
uint32 AddDiscarded(PlaceRig& rig) noexcept {
    rig.client.host.spawnError = ErrorCode::InvalidArgument;
    const uint32 label = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.client.host.spawnError = ErrorCode::None;
    CHECK((!rig.IsLive(label) && rig.Apply() == 0));
    return label;
}

// 처음부터 있던, 붙지 않은 객체를 count개 둔다.
void AddPlaced(PlaceRig& rig, uint32 count) noexcept {
    for (uint32 made = 0; made < count; ++made) {
        (void)rig.Add(0, static_cast<int32>(10 + made));
    }

    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Apply() == 0);
    rig.trace.Clear();
}

// 한 묶음에 어느 순서로 와도 부모부터 끝내고 옮긴다.
TEST(NetPlace_ParentsStartBeforeTheirChildren) {
    ReplicationTypes types;
    for (const bool childrenFirst : {false, true}) {
        PlaceRig rig(types);
        for (uint32 label = 1; label <= 4; ++label) {
            (void)rig.Add(0, static_cast<int32>(label));
        }

        for (uint32 depth = 1; depth < 4; ++depth) {
            const uint32 label = childrenFirst ? depth : depth + 1;
            rig.Move(label, childrenFirst ? depth + 1 : depth, static_cast<int32>(depth));
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(
            childrenFirst ? "finish:4 place:4 finish:3 place:3 finish:2 place:2 finish:1 place:1 "
                          : "finish:1 place:1 finish:2 place:2 finish:3 place:3 finish:4 "
                            "place:4 "));
        for (uint32 label = 1; label <= 4; ++label) {
            CHECK(rig.IsPlaced(label));
        }

        CHECK(rig.Apply() == 0);
        CHECK(rig.Traced("")); // 다시 하지 않는다
        CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
    }
}

// 부모의 생성을 잃으면 기다렸다가 함께 나타난다.
TEST(NetPlace_ChildrenWaitForLostParents) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 parent = rig.Add(0, 3);
    TestPacket lost;
    rig.Write(lost);
    const uint32 child = rig.Add(parent, 4);
    const uint32 grandchild = rig.Add(child, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Apply() == 2);
    CHECK((rig.Traced("") && !rig.IsFinished(child)));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 2.0);
    // 부모를 기다리는 것은 메모리를 기다리는 것이 아니다.
    CHECK(rig.client.stats.Total(StatReplApplyRetry) == 0);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("finish:1 place:1 finish:2 place:2 finish:3 place:3 "));
    CHECK((rig.IsPlaced(grandchild) && rig.Apply() == 0));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
}

// 있던 부모가 옮겨지는 묶음에 새 자식이 오면, 옮긴 뒤의 부모에 붙는다.
TEST(NetPlace_NewChildrenJoinMovedParents) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    rig.Move(1, 2, 7);
    const uint32 child = rig.Add(1, 8);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("place:1 finish:3 place:3 "));
    CHECK((rig.IsPlaced(1) && rig.IsPlaced(child)));
}

// 있던 자식이 아직 만들지 못한 부모로 옮겨 가면 옛 부모를 따라가지 않는다.
TEST(NetPlace_MovedChildrenLeaveTheOldParent) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 child = rig.Add(1, 5);
    CHECK((rig.Exchange() == ErrorCode::None && rig.IsPlaced(child)));
    rig.trace.Clear();
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 next = rig.Add(0, 1);
    rig.Move(child, next, 6);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("hold:2 "));
    CHECK((rig.Local(child) == PlaceSpot{.parent = 0, .value = 5}));
    CHECK(rig.client.replication.IsPlacePending(rig.IdOf(child)));
    CHECK((rig.Apply() == 2 && rig.Traced(""))); // 한 번만 뗀다
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK((rig.Traced("finish:3 place:3 place:2 ") && rig.IsPlaced(child)));
    CHECK(!rig.client.replication.IsPlacePending(rig.IdOf(child)));
}

// 막힌 것이 여러 단이면 위에서부터 붙는다. 가장 위의 것만 그 자리에 남는다.
TEST(NetPlace_BlockedChainsSettleFromTheTop) {
    ReplicationTypes types;
    for (const bool downward : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 3);
        const uint32 missing = AddDiscarded(rig);
        const uint32 top = downward ? 1 : 3;
        const uint32 bottom = downward ? 3 : 1;
        rig.Move(top, missing, 1);
        rig.Move(2, top, 2);
        rig.Move(bottom, 2, 3);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(downward ? "place:2 place:3 " : "place:2 place:1 "));
        CHECK((rig.IsPlaced(2) && rig.IsPlaced(bottom) && !rig.IsPlaced(top)));
        CHECK((rig.Apply() == 1 && rig.Traced("")));
        // 막힌 것에 새로 붙는 자식도 보인다.
        const uint32 child = rig.Add(top, 4);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Traced("finish:5 place:5 ") && rig.IsPlaced(child)));
        // 바르게 붙어 있던 자식은 값만 받아도 떨어지지 않는다.
        rig.Move(child, top, 9);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Traced("place:5 ") && rig.IsPlaced(child)));
        rig.Move(top, 0, 5);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == 0 && rig.IsPlaced(top) && rig.IsPlaced(bottom)));
    }
}

// 서로의 위아래가 바뀌고 한쪽 레코드를 잃는다. 남은 값이 올 때까지 아무것도 떼지 않는다.
TEST(NetPlace_LostRecordsMayMakeCycles) {
    ReplicationTypes types;
    for (const uint32 count : {2u, 3u}) {
        PlaceRig rig(types);
        AddPlaced(rig, count);
        for (uint32 label = 2; label <= count; ++label) {
            rig.Move(label, label - 1, static_cast<int32>(label)); // count → … → 1
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        rig.trace.Clear();
        TestPacket lost;
        rig.Move(2, 0, 20);
        rig.Write(lost);
        rig.Move(1, count, 30);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == 1 && rig.Traced("")));
        CHECK((rig.Local(1) == PlaceSpot{.parent = 0, .value = 10}));
        CHECK((rig.Local(2) == PlaceSpot{.parent = 1, .value = 2}));
        CHECK(rig.client.stats.Value(StatReplWaitingParent) == 1.0);
        rig.Lose(lost);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Traced("place:2 place:1 ") && rig.Apply() == 0));
        for (uint32 label = 1; label <= count; ++label) {
            CHECK(rig.IsPlaced(label));
        }
    }
}

// 이쪽 게임이 붙여 고리가 되었으면 받은 값대로 되돌리고 옮긴다.
TEST(NetPlace_LocalAttachmentsYieldToReceivedOnes) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    CHECK((rig.AttachLocally(2, 1, 0) && !rig.AttachLocally(1, 2, 0)));
    rig.Move(1, 2, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("place:2 place:1 ") && rig.IsPlaced(1) && rig.IsPlaced(2)));

    // 사이의 것이 더는 받지 않는 객체면 그것을 뗀다.
    rig.Move(1, 0, 6);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(2);
    rig.Settle();
    CHECK(rig.IsReleased(2));
    rig.trace.Clear();
    CHECK((rig.AttachLocally(2, 1, 0) && rig.AttachLocally(3, 2, 0)));
    rig.Move(1, 3, 7);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("place:1 ") && rig.IsPlaced(1)));
    CHECK((rig.Local(2).parent == 0 && rig.Local(3).parent == 2));
}

// 고리의 다른 쪽이 오지 않은 부모를 기다리면 그것을 떼어 고리를 푼다.
TEST(NetPlace_CyclesThroughBlockedParentsOpen) {
    ReplicationTypes types;
    for (const bool withChild : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 missing = AddDiscarded(rig);
        rig.Move(2, 1, 4);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.trace.Clear();
        rig.Move(1, 2, 5);
        rig.Move(2, missing, 6);
        if (withChild) {
            (void)rig.Add(1, 7);
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(withChild ? "hold:2 place:1 finish:4 place:4 " : "hold:2 place:1 "));
        CHECK((rig.IsPlaced(1) && rig.Local(2).parent == 0 && rig.Apply() == 1));
    }
}

// 옮길 것 둘이 잃은 레코드 때문에 서로를 기다린다. 거기에 매달린 것의 번호가 작아도 그것부터
// 지나치지 않는다. 지나치면 그 아래의 새 객체가 옛 자리에서 시작한다.
TEST(NetPlace_FollowersOfBlockedCyclesAreNotPassedFirst) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 follower = rig.Add(0, 1);
    const uint32 first = rig.Add(0, 2);
    const uint32 second = rig.Add(0, 3);
    const uint32 underSecond = rig.Add(second, 4);
    const uint32 underFirst = rig.Add(first, 5);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    rig.Pause(underSecond);
    rig.Pause(underFirst);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(underSecond, 0, 6); // 둘은 가지 않는다
    rig.Move(underFirst, 0, 7);
    rig.Move(first, underSecond, 8);
    rig.Move(second, underFirst, 9);
    rig.Move(follower, first, 10);
    const uint32 child = rig.Add(follower, 11);
    bool startedInPlace = false;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
        startedInPlace = startedInPlace || (event.Is("finish", child) && rig.IsPlaced(follower));
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((startedInPlace && rig.IsPlaced(follower) && rig.IsPlaced(child)));
}

// 메모리가 없어 옮기지 못한 것은 다음 단계에 다시 한다. 거기에 붙는 것은 그것을 기다리지 않는다.
TEST(NetPlace_FailedPlacesAreTriedAgain) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    rig.placeFails = true;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&rig](const PlaceEvent& event) noexcept {
        rig.placeFails = rig.placeFails && !event.Is("fail", 1);
    });
    rig.Move(1, 0, 2);
    const uint32 child = rig.Add(1, 3);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("fail:1 finish:2 place:2 ") && rig.IsPlaced(child)));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
    CHECK(rig.client.stats.Total(StatReplApplyRetry) == 1);
    CHECK((rig.Apply() == 0 && rig.Traced("place:1 ") && rig.IsPlaced(1)));
}

// 부모의 부분에 붙는다. 부분이 늦으면 기다리고, 이쪽에서 버렸으면 부모의 루트에 붙는다.
TEST(NetPlace_PartsAreWaitedForUnlessLost) {
    ReplicationTypes types;
    for (const bool lost : {false, true}) {
        PlaceRig rig(types);
        if (lost) {
            rig.client.host.lost.Set(2);
        }

        const uint32 parent = rig.Add(0, 1);
        const uint32 child = rig.Add();
        rig.Move(child, parent, 2, true);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.client.host.lost.Clear(2);
        CHECK(rig.Apply() == 0);
        CHECK(rig.IsPlaced(child));
        CHECK(rig.client.replication.IsPlacementPartLost(rig.IdOf(child)) == lost);
        CHECK(!rig.client.replication.IsPlacementPartLost(rig.IdOf(parent)));
    }
}

// 기다리는 객체를 이쪽 게임이 없애면 더 기다리지 않는다. 끝낸 것도 끝내지 않은 것도 같다.
TEST(NetPlace_LostWaitingObjectsLeaveTheQueue) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 missing = AddDiscarded(rig);
    rig.Move(1, missing, 1);
    const uint32 child = rig.Add(missing, 2);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 2 && rig.Traced("")));
    rig.KillLocally(1);
    rig.KillLocally(child);
    CHECK(rig.Apply() == 0);
    CHECK(rig.Count("place:1") + rig.Count("place:3") == 0);
    rig.client.replication.RequestPlace(rig.IdOf(1)); // 없는 객체에는 표시하지 않는다
    CHECK(rig.Apply() == 0);
}

// 옮기는 동안 게임 코드가 자기나 부모나 자식을 없애거나 붙인다.
TEST(NetPlace_NoticesMayChangeTheOthers) {
    ReplicationTypes types;
    for (const uint32 victim : {1u, 2u, 3u}) {
        PlaceRig rig(types);
        AddPlaced(rig, 3);
        rig.Move(1, 0, 20);
        rig.Move(2, 1, 21);
        rig.Move(3, 2, 22);
        rig.onEvent =
            PlaceRig::Hook::CreateLambda([&rig, victim](const PlaceEvent& event) noexcept {
                if (event.Is("place", 2)) {
                    rig.KillLocally(victim);
                }
            });
        CHECK(rig.Exchange() == ErrorCode::None);
        for (uint32 label = 1; label <= 3; ++label) {
            CHECK(rig.IsLive(label) == (label != victim));
        }

        // 없앤 부모를 가리키는 것만 기다린다.
        CHECK(rig.Apply() == (victim == 2 ? 1u : 0u));
        CHECK((victim == 1 || rig.IsPlaced(1)));
        CHECK((victim != 1 || rig.IsPlaced(3)));
    }

    // 받은 자리로 옮기는 동안 거꾸로 붙인다. 다음 단계에 받은 값이 이긴다.
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    rig.Move(1, 2, 5);
    bool once = true;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&rig, &once](const PlaceEvent& event) noexcept {
        if (once && event.Is("place", 1)) {
            once = false;
            CHECK((rig.AttachLocally(1, 0, 0) && rig.AttachLocally(2, 1, 0)));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.client.replication.RequestPlace(rig.IdOf(1));
    CHECK((rig.Apply() == 0 && rig.IsPlaced(1) && rig.IsPlaced(2)));
}

// 끝내는 동안 게임 코드가 붙을 부모를 없애거나 거꾸로 붙인다. 끝낸 뒤에 다시 물어본다.
TEST(NetPlace_StartingObjectsMayLoseTheirParent) {
    ReplicationTypes types;
    for (const bool killed : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        const uint32 child = rig.Add(1, 5);
        rig.onEvent =
            PlaceRig::Hook::CreateLambda([&rig, killed](const PlaceEvent& event) noexcept {
                if (!event.Is("finish", 2)) {
                    return;
                }

                if (killed) {
                    rig.KillLocally(1);
                } else {
                    CHECK(rig.AttachLocally(1, 2, 0));
                }
            });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(killed ? "finish:2 " : "finish:2 place:1 place:2 "));
        CHECK(rig.Apply() == (killed ? 1u : 0u));
        CHECK((killed || (rig.IsPlaced(1) && rig.IsPlaced(child))));
    }
}

// 수신 단계 사이에 게임이 부모를 없앴으면, 앞 단계에 옮길 수 있던 것도 다시 물어본다.
TEST(NetPlace_ParentsMayEndBetweenFrames) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    rig.placeFails = true;
    rig.Move(2, 1, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 1 && rig.Count("fail:2") > 0));
    rig.placeFails = false;
    rig.KillLocally(1);
    rig.trace.Clear();
    rig.SetSpeed(3, 7); // 배치와 무관한 레코드다
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("") && rig.Apply() == 1 && rig.Local(2).parent == 0));
}

// 부모가 만들어졌지만 끝내지 못했으면 자식은 나타나지 않고, 기다려도 오지 않는다고 알린다.
TEST(NetPlace_ParentsThatFailToStartAreNotJoined) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 parent = rig.Add(0, 1);
    const uint32 child = rig.Add(parent, 2);
    rig.client.host.finishError = ErrorCode::InvalidArgument;
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.client.host.finishError = ErrorCode::None;
    CHECK((logs.errors == 1 && !rig.IsFinished(child)));
    CHECK((rig.Apply() == 1 && rig.Apply(PlaceRig::LimitMs) == 1));
    CHECK((logs.errors == 2 && logs.warnings == 0 && !rig.IsFinished(child)));
    rig.Move(child, 0, 3);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 0 && rig.IsPlaced(child)));
}

// 받은 값과 같아도 부탁하면 다시 맞춘다.
TEST(NetPlace_RequestsPlaceAgain) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    REQUIRE(rig.AttachLocally(1, 0, 99));
    CHECK((rig.Apply() == 0 && rig.Local(1).value == 99));
    rig.client.replication.RequestPlace(rig.IdOf(1));
    rig.client.replication.RequestPlace(rig.IdOf(1));
    CHECK(rig.client.replication.IsPlacePending(rig.IdOf(1)));
    CHECK((rig.Apply() == 0 && rig.Traced("place:1 ") && rig.IsPlaced(1)));
    rig.client.replication.RequestPlace(NetObjectId{});
    rig.client.replication.RequestPlace(NetObjectId(500, 3));
    CHECK((rig.Apply() == 0 && rig.Traced("")));

    // 같은 값을 다시 받아도 맞춘다.
    REQUIRE(rig.AttachLocally(1, 0, 98));
    rig.server.replication.Resend(rig.connection, rig.IdOf(1));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.IsPlaced(1));
}

// 부모를 5초 넘게 기다리면 한 번 알린다. 부모를 이쪽에서 버렸으면 오류다.
TEST(NetPlace_LongWaitsAreReportedOnce) {
    ReplicationTypes types;
    for (const bool discarded : {false, true}) {
        PlaceRig rig(types);
        uint32 parent = 0;
        TestPacket unread;
        if (discarded) {
            parent = AddDiscarded(rig);
        } else {
            parent = rig.Add();
            rig.Write(unread);
        }

        (void)rig.Add(parent, 1);
        (void)rig.Add(parent, 2);
        CHECK(rig.Exchange() == ErrorCode::None);
        LogCounter logs(types.allocator);
        CHECK(rig.Apply() == 2);
        CHECK(rig.Apply(PlaceRig::LimitMs - 1) == 2);
        CHECK((logs.warnings == 0 && logs.errors == 0));
        CHECK(rig.Apply(1) == 2);
        CHECK((logs.warnings == (discarded ? 0u : 1u) && logs.errors == (discarded ? 1u : 0u)));
        CHECK(rig.Apply(PlaceRig::LimitMs) == 2);
        CHECK(logs.warnings + logs.errors == 1);
        // 떼면 나타난다.
        rig.Move(parent + 1, 0, 3);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == 1 && rig.IsPlaced(parent + 1)));
    }
}

// 접속할 때 자식이 많아도 묶음마다 모두에게 묻지 않는다.
TEST(NetPlace_IdleWaitsAreNotAskedAgain) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 parent = rig.Add();
    TestPacket unread;
    rig.Write(unread);
    for (int32 child = 0; child < 8; ++child) {
        (void)rig.Add(parent, child);
    }

    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Apply() == 8);
    rig.asked = 0;
    for (int32 round = 1; round < 5; ++round) {
        rig.SetSpeed(1, round);
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    CHECK(rig.asked == 0);
    CHECK(rig.Apply() == 8);
    CHECK((rig.asked >= 8 && rig.asked <= 16));
}

// 할당이 어디서 실패해도 다시 하면 부모부터 제자리에 놓인다.
TEST(NetPlace_FailedAllocationsStillSettle) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    for (const bool persistent : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint32 attempt = 1; failed; ++attempt) {
            SystemAllocator objects;
            rocks::test::NFailAllocator objectsFailing(objects);
            PlaceRig rig(types, &objectsFailing);
            AddPlaced(rig, 2);
            rig.Move(1, 2, 4);
            const uint32 child = rig.Add(1, 5);
            const uint32 parent = rig.Add(0, 6);
            rig.Move(2, parent, 7);
            TestPacket packet;
            rig.Write(packet);
            // 두 allocator를 차례로 세지 않고 같은 번째에서 함께 실패시킨다.
            if (persistent) {
                failing.FailFromAttempt(attempt);
                objectsFailing.FailFromAttempt(attempt);
            } else {
                failing.FailOnAttempt(attempt);
                objectsFailing.FailOnAttempt(attempt);
            }

            const ErrorCode error = ReadPacket(rig.client, packet.Body());
            failed = failing.Attempts() >= attempt || objectsFailing.Attempts() >= attempt;
            failing.DisableFailure();
            objectsFailing.DisableFailure();
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            failures += error == ErrorCode::OutOfMemory ? 1 : 0;
            Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
            rig.Settle();
            // 첫 값을 견줄 메모리가 없었으면 끝낸 다음 단계에 한 번 더 쓴다.
            (void)rig.Apply();
            CHECK(rig.Apply() == 0);
            for (uint32 label = 1; label <= 4; ++label) {
                CHECK(rig.IsPlaced(label));
            }

            CHECK((rig.Count("finish:3") == 1 && rig.Count("finish:4") == 1));
            CHECK(rig.IsPlaced(child));
        }

        CHECK(failures > 0);
    }
}

} // namespace net_replication_place_tests_file
} // namespace rocks::net::test
