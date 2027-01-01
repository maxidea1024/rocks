#include "NetPlaceTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <NetBase/NetMemory.h>

// 부모를 기다리는 채로 복제가 끝난 객체를 놓는 시험이다(Docs/Design/GameNetworking 6.32절 "떼어
// 내기").
namespace rocks::net::test {
namespace net_replication_place_release_tests_file {

using namespace reflection_fixture;

// 이쪽에 끝내 오지 않을 부모다. 생성은 잃은 채이고 서버는 곧 없앤다.
uint32 AddLostParent(PlaceRig& rig, TestPacket& lost) noexcept {
    const uint32 label = rig.Add();
    rig.Write(lost);
    return label;
}

void DestroyLostParent(PlaceRig& rig, uint32 label, const TestPacket& lost) noexcept {
    rig.Destroy(label);
    rig.Lose(lost);
    rig.Settle();
    CHECK(!rig.IsLive(label));
}

PlaceSpot Final(int32 value) noexcept {
    return PlaceSpot{.parent = 0, .value = value + PlaceRig::FinalOffset};
}

// 새 객체는 5초 뒤 끝낼 때의 자리에서 나타나고, 그 자리를 받지 못했으면 나타나지 않는다.
TEST(NetPlace_NewObjectsAreReleasedAtTheirLastPlace) {
    ReplicationTypes types;
    for (const bool withFinal : {false, true}) {
        PlaceRig rig(types);
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        const uint32 child = rig.Add(parent, 4);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(child, withFinal);
        DestroyLostParent(rig, parent, lost);
        LogCounter logs(types.allocator);
        CHECK(rig.Apply() == 1);
        CHECK((rig.Apply(PlaceRig::LimitMs - 1) == 1 && rig.Traced("")));
        CHECK(rig.Apply(1) == 0);
        CHECK(rig.Traced(withFinal ? "final:2 finish:2 place:2 detach:2 " : "destroy:2 "));
        CHECK(rig.IsReleased(child) == withFinal);
        CHECK((!withFinal || rig.Local(child) == Final(4)));
        CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
        // 오래 기다린 것과 붙이지 못한 것을 한 번씩 알린다. 잃은 값은 없다.
        CHECK((logs.warnings == 2 && logs.errors == 0));
        CHECK(rig.client.replication.ObjectCount() == 0);
    }
}

// 있던 객체는 없애지 않는다. 끝낼 때의 자리를 모르면 지금 자리에 남는다.
TEST(NetPlace_StartedObjectsStayWithoutTheirLastPlace) {
    ReplicationTypes types;
    for (const bool withFinal : {false, true}) {
        PlaceRig rig(types);
        const uint32 child = rig.Add(0, 9);
        CHECK((rig.Exchange() == ErrorCode::None && rig.IsPlaced(child)));
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        rig.Move(child, parent, 4);
        rig.Stop(child, withFinal);
        DestroyLostParent(rig, parent, lost);
        rig.trace.Clear();
        CHECK((rig.Apply() == 1 && rig.Apply(PlaceRig::LimitMs) == 0));
        CHECK(rig.Traced(withFinal ? "final:1 place:1 detach:1 " : "detach:1 "));
        CHECK((rig.Local(child) == (withFinal ? Final(4) : PlaceSpot{.parent = 0, .value = 9})));
        CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
    }
}

// 기다림의 끝이 메모리면 아무리 오래여도 놓지 않는다. 값을 잃지 않는다.
TEST(NetPlace_BusyParentsAreWaitedFor) {
    ReplicationTypes types;
    PlaceRig rig(types);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 child = rig.Add(parent, 2);
    const uint32 grandchild = rig.Add(child, 3);
    CHECK(rig.Exchange() == ErrorCode::None);
    // 가리키는 쪽을 먼저 끝낸다. 먼저 끝낸 것을 가리키면 null이 간다.
    rig.Stop(grandchild);
    rig.Stop(child);
    rig.client.host.spawnError = ErrorCode::OutOfMemory;
    rig.Lose(lost);
    rig.Settle();
    for (uint32 round = 0; round < 4; ++round) {
        CHECK(rig.Apply(PlaceRig::LimitMs) == 3);
    }

    CHECK(rig.Traced(""));
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK(
        rig.trace.View().StartsWith("finish:1 place:1 finish:2 place:2 finish:3 place:3 detach:"));
    CHECK((rig.Local(child) == rig.Server(child) && rig.Local(grandchild) == rig.Server(3)));
    CHECK((rig.IsReleased(child) && rig.IsReleased(grandchild)));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 0);
}

// 여러 단이 함께 기다리면 위의 것만 끝낼 때의 자리에 놓이고 아래는 거기에 붙는다.
TEST(NetPlace_ReleasedChainsKeepTheirShape) {
    ReplicationTypes types;
    for (const bool started : {false, true}) {
        PlaceRig rig(types);
        TestPacket lost;
        uint32 parent = 0;
        uint32 first = 1;
        uint32 second = 2;
        if (started) {
            (void)rig.Add(0, 1);
            (void)rig.Add(0, 2);
            CHECK(rig.Exchange() == ErrorCode::None);
            parent = AddLostParent(rig, lost);
            rig.Move(first, parent, 3);
            rig.Move(second, first, 4);
        } else {
            parent = AddLostParent(rig, lost);
            first = rig.Add(parent, 3);
            second = rig.Add(first, 4);
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(second);
        rig.Stop(first);
        DestroyLostParent(rig, parent, lost);
        CHECK(rig.Apply() == (started ? 1u : 2u)); // 있던 자식은 지금 자리의 부모에 이미 붙었다
        CHECK(rig.Apply(PlaceRig::LimitMs) == 0);
        CHECK((rig.IsReleased(first) && rig.IsReleased(second)));
        CHECK((rig.Local(first) == Final(3) && rig.Local(second) == rig.Server(second)));
        CHECK(rig.Count(started ? "final:1" : "final:2") == 1);
        CHECK(rig.Count(started ? "final:2" : "final:3") == 0);
    }
}

// 부모와 자식을 함께 놓으면 대기열의 순서와 무관하게 부모부터 끝난다.
TEST(NetPlace_ReleasedParentsStartFirst) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 child = rig.Add(0, 1);
    const uint32 parent = rig.Add(0, 2);
    rig.Move(child, parent, 3);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(child);
    rig.Stop(parent);
    rig.Settle();
    CHECK(rig.Traced(""));
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK(rig.trace.View().StartsWith("finish:2 place:2 finish:1 place:1 detach:"));
    CHECK((rig.IsReleased(child) && rig.IsReleased(parent)));
    CHECK((rig.Local(child) == rig.Server(child) &&
           rig.client.stats.Total(StatReplDetachedUnfinished) == 0));
}

// 범위 밖에서 끝난 객체에는 마지막 값이 오지 않는다. 그래서 끝낸 것끼리 서로를 가리킬 수 있다.
// 하나를 끝낼 때의 자리에 두어 푼다.
TEST(NetPlace_ReleasedCyclesOpen) {
    ReplicationTypes types;
    PlaceRig rig(types);
    TestPacket lost;
    const uint32 first = rig.Add(0, 1);
    rig.Write(lost);
    const uint32 second = rig.Add(first, 2);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(second);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(second, 0, 9); // 가지 않는다
    rig.Move(first, second, 3);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 2 && rig.Traced("")));
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    CHECK(rig.Apply(PlaceRig::LimitMs) == 0);
    CHECK((rig.IsReleased(first) && rig.IsReleased(second)));
    CHECK((rig.Local(first) == Final(3)));
    CHECK((rig.Local(second) == PlaceSpot{.parent = first, .value = 2}));
    CHECK((rig.Count("final:1") == 1 && rig.Count("final:2") == 0));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
}

// 고리에 매달리기만 한 것은 번호가 작아도 먼저 고르지 않는다. 고리가 풀린 뒤 제자리에 붙는다.
TEST(NetPlace_FollowersOfReleasedCyclesStayAttached) {
    ReplicationTypes types;
    PlaceRig rig(types);
    TestPacket lost;
    const uint32 follower = rig.Add(0, 5);
    const uint32 first = rig.Add(0, 1);
    rig.Write(lost);
    const uint32 second = rig.Add(first, 2);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(second);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(second, 0, 9); // 가지 않는다
    rig.Move(first, second, 3);
    rig.Move(follower, first, 6);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 3 && rig.Traced("")));
    rig.Stop(follower);
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    CHECK(rig.Apply(PlaceRig::LimitMs) == 0);
    CHECK((rig.IsReleased(follower) && rig.IsReleased(first) && rig.IsReleased(second)));
    CHECK((rig.Local(follower) == PlaceSpot{.parent = first, .value = 6}));
    CHECK((rig.Local(first) == Final(3)));
    CHECK((rig.Local(second) == PlaceSpot{.parent = first, .value = 2}));
    CHECK((rig.Count("final:1") == 0 && rig.Count("final:2") == 1));
}

// 서로를 미루는 고리에 매달린 것도 그 고리보다 먼저 놓지 않는다.
TEST(NetPlace_FollowersOfLiveCyclesAreReleasedLater) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 follower = rig.Add(0, 8);
    const uint32 first = rig.Add(0, 1);
    const uint32 live = rig.Add(0, 2);
    const uint32 second = rig.Add(first, 3);
    rig.Move(follower, first, 8);
    CHECK(rig.Exchange() == ErrorCode::None);
    // 범위 밖이 된 것의 새 값은 오지 않는다. 그래서 받은 값만 고리다.
    rig.Pause(second);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(second, 0, 4);
    rig.Move(live, second, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(live);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(live, 0, 6);
    rig.Move(first, live, 7);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(first);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(follower);
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    rig.client.host.spawnError = ErrorCode::None;
    CHECK((rig.Apply() == 4 && rig.Traced("")));
    (void)rig.Apply(PlaceRig::LimitMs);
    CHECK((!rig.IsLive(first) && !rig.IsReleased(follower))); // 끝낼 때의 자리를 받지 못했다
    (void)rig.Apply();
    CHECK((!rig.IsLive(second) && rig.IsLive(live) && !rig.IsFinished(live)));
    CHECK((rig.IsReleased(follower) && rig.Local(follower) == Final(8)));
    CHECK(rig.Apply() == 1);
}

// 무관한 고리가 많아도 한 번에 고리마다 하나씩 놓고, 묻는 횟수는 수에 비례한다.
TEST(NetPlace_ManyReleasedCyclesOpenTogether) {
    ReplicationTypes types;
    for (const bool throughLive : {false, true}) {
        uint32 asked[2]{};
        usize run = 0;
        for (const uint32 count : {8u, 32u}) {
            PlaceRig rig(types);
            rig.client.host.spawnError = ErrorCode::Busy;
            // 고리마다 번호가 셋이다: first, live, second. live는 끼지 않을 수도 있다.
            for (uint32 made = 0; made < count; ++made) {
                const uint32 first = rig.Add(0, 1);
                (void)rig.Add(0, 2);
                (void)rig.Add(first, 3);
            }

            const auto forEach = [&](auto&& visit) noexcept {
                for (uint32 made = 0; made < count; ++made) {
                    visit(3 * made + 1, 3 * made + 2, 3 * made + 3);
                }

                rig.Settle();
            };
            // 범위 밖이 된 것의 새 값은 오지 않는다. 그래서 받은 값만 고리다.
            forEach([](uint32, uint32, uint32) noexcept {});
            forEach([&](uint32, uint32, uint32 second) noexcept { rig.Pause(second); });
            forEach([&](uint32, uint32 live, uint32 second) noexcept {
                rig.Move(second, 0, 4);
                rig.Move(live, throughLive ? second : 0, 5);
            });
            if (throughLive) {
                forEach([&](uint32, uint32 live, uint32) noexcept { rig.Pause(live); });
            }

            forEach([&](uint32 first, uint32 live, uint32 second) noexcept {
                if (throughLive) {
                    rig.Move(live, 0, 6);
                }

                rig.Move(first, throughLive ? live : second, 7);
            });
            forEach([&](uint32 first, uint32, uint32) noexcept { rig.Stop(first); });
            forEach([&](uint32, uint32, uint32 second) noexcept { rig.Stop(second); });
            rig.client.host.spawnError = ErrorCode::None;
            CHECK(rig.Apply() == (throughLive ? 3 : 2) * count);
            rig.asked = 0;
            (void)rig.Apply(PlaceRig::LimitMs);
            asked[run++] = rig.asked;
            forEach([&](uint32 first, uint32 live, uint32 second) noexcept {
                CHECK((rig.IsReleased(first) && rig.Local(first) == Final(7)));
                CHECK((throughLive || rig.IsReleased(second)));
                CHECK((throughLive || rig.Local(second) == PlaceSpot{.parent = first, .value = 3}));
                CHECK((throughLive || rig.IsPlaced(live)));
            });
        }

        CHECK((asked[0] != 0 && asked[1] < 6 * asked[0]));
    }
}

// 무엇을 놓을지 따라가다 메모리가 떨어지면 놓지 않고 다음에 다시 한다.
TEST(NetPlace_ReleaseSurvivesFailedAllocations) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    for (const bool persistent : {false, true}) {
        bool failed = true;
        uint32 attempt = 1;
        for (; failed; ++attempt) {
            PlaceRig rig(types);
            TestPacket lost;
            const uint32 parent = AddLostParent(rig, lost);
            const uint32 top = rig.Add(parent, 3);
            const uint32 middle = rig.Add(top, 4);
            const uint32 bottom = rig.Add(middle, 5);
            CHECK(rig.Exchange() == ErrorCode::None);
            rig.Stop(bottom);
            rig.Stop(middle);
            rig.Stop(top);
            DestroyLostParent(rig, parent, lost);
            CHECK(rig.Apply() == 3);
            if (persistent) {
                failing.FailFromAttempt(attempt);
            } else {
                failing.FailOnAttempt(attempt);
            }

            (void)rig.Apply(PlaceRig::LimitMs);
            failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            (void)rig.Apply();
            CHECK(rig.Apply() == 0);
            CHECK((rig.IsReleased(top) && rig.IsReleased(middle) && rig.IsReleased(bottom)));
            CHECK((rig.Count("finish:2") == 1 && rig.Count("finish:3") == 1));
        }

        CHECK(attempt > 2); // 실패시킨 할당이 있었다
    }
}

// 고리의 한쪽이 옮길 것 없이 먼저 놓이면, 더는 값이 오지 않는 그것을 떼고 붙는다.
TEST(NetPlace_ReleasedParentsYieldToReceivedPlaces) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 first = rig.Add(0, 1);
    const uint32 second = rig.Add(first, 2);
    CHECK((rig.Exchange() == ErrorCode::None && rig.IsPlaced(second)));
    rig.Pause(second);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(second, 0, 9);
    rig.Move(first, second, 3);
    rig.trace.Clear();
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 1 && rig.Traced("")));
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    CHECK(rig.Apply() == 0);
    CHECK((rig.IsReleased(first) && rig.IsReleased(second)));
    CHECK((rig.Local(first) == rig.Server(first) && rig.Local(second).parent == 0));
    CHECK(rig.Count("final:1") + rig.Count("final:2") == 0);
}

// 떼어 낼 것 사이에 계속 복제되는 새 객체가 끼어 있으면, 위의 것이 놓이고 그것이 끝난 뒤에 붙는다.
TEST(NetPlace_ReleasedChainsWaitForLiveObjectsBetween) {
    ReplicationTypes types;
    PlaceRig rig(types);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 top = rig.Add(parent, 3);
    const uint32 middle = rig.Add(top, 4);
    const uint32 bottom = rig.Add(middle, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(middle); // top을 끝내면 바뀔 값이 가지 않는다
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(bottom);
    rig.Stop(top);
    DestroyLostParent(rig, parent, lost);
    CHECK((rig.Apply() == 3 && rig.Apply(PlaceRig::LimitMs) == 2));
    CHECK((rig.IsReleased(top) && rig.Local(top) == Final(3)));
    CHECK((!rig.IsReleased(bottom) && rig.Apply() == 0));
    CHECK((rig.Local(middle) == PlaceSpot{.parent = top, .value = 4}));
    CHECK((rig.IsReleased(bottom) && rig.Local(bottom) == rig.Server(bottom)));
    CHECK(rig.Count("final:4") == 0);
}

// 부모도 떼어 낼 것인데 아직 5초를 기다리지 않았으면, 먼저 온 자식이 함께 기다린다.
TEST(NetPlace_OverdueChildrenWaitForTheirParent) {
    ReplicationTypes types;
    PlaceRig rig(types);
    TestPacket lostTop;
    TestPacket lostParent;
    const uint32 top = AddLostParent(rig, lostTop);
    const uint32 parent = rig.Add(top, 3);
    rig.Write(lostParent);
    const uint32 child = rig.Add(parent, 4);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Apply() == 1);
    CHECK(rig.Apply(PlaceRig::LimitMs - 1'000) == 1);
    rig.Lose(lostParent);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(child);
    rig.Stop(parent);
    DestroyLostParent(rig, top, lostTop);
    CHECK(rig.Apply() == 2);
    CHECK((rig.Apply(1'000) == 2 && rig.Traced("")));
    CHECK(rig.Apply(PlaceRig::LimitMs - 1'000) == 0);
    CHECK((rig.Local(parent) == Final(3) && rig.Local(child) == rig.Server(child)));
    CHECK((rig.Count("final:2") == 1 && rig.Count("final:3") == 0));
}

// 멈춰 있던 동안에는 부모가 만들어질 틈이 없었다. 그 시간으로 떼어 내지 않는다.
TEST(NetPlace_StallsDoNotReleaseWaitingObjects) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 holder = rig.Add(0, 9);
    CHECK(rig.Exchange() == ErrorCode::None);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    rig.Move(holder, parent, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(holder);
    DestroyLostParent(rig, parent, lost);
    CHECK(rig.Apply() == 1);
    CHECK((rig.ApplyAfterStall(60'000) == 1 && !rig.IsReleased(holder)));
    CHECK((rig.Apply(PlaceRig::LimitMs - 251) == 1 && !rig.IsReleased(holder)));
    CHECK((rig.Apply(1) == 0 && rig.IsReleased(holder)));
}

// 함께 놓는 것 가운데 둘 곳을 몰라 없앤 것이 있으면, 그것을 가리키던 필드는 null이 된 뒤에 놓인다.
TEST(NetPlace_ReleasedObjectsForgetRemovedOnes) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 holder = rig.Add(0, 9);
    CHECK(rig.Exchange() == ErrorCode::None);
    const ObjectHandle limb = rig.PartOf(holder, 2);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 removed = rig.Add(parent, 4);
    rig.Move(holder, parent, 5);
    rig.Link(holder, removed);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(holder);
    rig.Stop(removed, false);
    DestroyLostParent(rig, parent, lost);
    LogCounter logs(types.allocator);
    CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs) == 0));
    CHECK((rig.IsReleased(holder) && !rig.IsLive(removed)));
    auto held = rig.client.registry.Resolve<PlaceRig::Links>(rig.client.host.access, limb);
    REQUIRE(held);
    CHECK(held.Value().Get().Value()->target.Handle().IsNull());
    CHECK(logs.errors == 0);
}

// 비우면 기다리지 않고 놓는다. 실패 상태면 옮기지 않고 지금 자리에 놓는다.
TEST(NetPlace_ClearReleasesWaitingObjects) {
    ReplicationTypes types;
    for (const bool rejected : {false, true}) {
        PlaceRig rig(types);
        const uint32 old = rig.Add(0, 9);
        CHECK(rig.Exchange() == ErrorCode::None);
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        const uint32 child = rig.Add(parent, 4);
        rig.Move(old, parent, 5);
        const uint32 staying = rig.Add(parent, 6); // 복제가 끝나지 않았으므로 없앤다
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(old);
        rig.Stop(child);
        DestroyLostParent(rig, parent, lost);
        rig.trace.Clear();
        if (rejected) {
            CHECK(!rig.client.replication.ReadMessage(Span<const uint8>(), rig.client.context));
        }

        rig.client.replication.Clear(rig.client.context);
        CHECK((rig.IsReleased(old) && rig.IsReleased(child) == !rejected));
        CHECK(!rig.IsLive(staying));
        CHECK((rig.Local(old) == (rejected ? PlaceSpot{.parent = 0, .value = 9} : Final(5))));
        CHECK((rejected || rig.Local(child) == Final(4)));
        CHECK(rig.Count("place:1") == (rejected ? 0u : 1u));
        CHECK((rig.client.replication.ObjectCount() == 0 &&
               rig.client.replication.Store().Count() == 0));
        CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
    }
}

// 기다리는 객체의 번호로 새 객체가 오면 앞의 것을 먼저 놓는다.
TEST(NetPlace_ReusedNumbersReleaseWaitingObjects) {
    ReplicationTypes types;
    PlaceRig rig(types, nullptr, {.maxObjects = 3});
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 child = rig.Add(parent, 4);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(child);
    DestroyLostParent(rig, parent, lost);
    CHECK((rig.Apply() == 1 && rig.server.replication.AwaitingReuse() == 0));
    rig.trace.Clear();
    const uint32 next = rig.Add(0, 7);
    const uint32 other = rig.Add(next, 8);
    CHECK((rig.IdOf(next).Index() == rig.IdOf(child).Index() ||
           rig.IdOf(other).Index() == rig.IdOf(child).Index()));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.trace.View().Contains("final:2 finish:2 place:2 detach:2 "));
    CHECK((rig.IsReleased(child) && rig.Local(child) == Final(4)));
    CHECK((rig.Apply() == 0 && rig.IsPlaced(next) && rig.IsPlaced(other)));
}

// 끝낼 때의 자리로 옮기는 것도 실패하면 지금 자리에 두고 놓는다. 끝없이 되풀이하지 않는다.
TEST(NetPlace_ReleaseSurvivesFailedPlaces) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 old = rig.Add(0, 9);
    CHECK(rig.Exchange() == ErrorCode::None);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    rig.Move(old, parent, 4);
    const uint32 child = rig.Add(parent, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(old);
    rig.Stop(child);
    DestroyLostParent(rig, parent, lost);
    rig.placeFails = true;
    rig.trace.Clear();
    CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs) == 0));
    CHECK((rig.IsReleased(old) && rig.IsReleased(child) && rig.Local(old).value == 9));
    CHECK((rig.Count("fail:1") == 1 && rig.Count("finish:3") == 1));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 2);
}

// 이쪽 게임이 거꾸로 붙인 것을 옮기지 못한 채 비운다. 서로 다시 옮기려 하지 않고 끝난다.
TEST(NetPlace_ClearEndsWhenCyclesCannotOpen) {
    ReplicationTypes types;
    for (const bool pinned : {false, true}) {
        PlaceRig rig(types);
        const uint32 child = rig.Add(0, 1);
        const uint32 parent = rig.Add(0, 2);
        CHECK(rig.Exchange() == ErrorCode::None);
        REQUIRE(rig.AttachLocally(parent, child, 0));
        Optional<EncodePin> pin;
        if (pinned) {
            auto made =
                rig.client.registry.PinForEncode(rig.client.host.access, rig.PartOf(parent, 1));
            REQUIRE(made);
            pin.Emplace(rocks::Move(made.Value()));
            rig.Move(parent, 0, 8); // 쓰지 못한다
        }

        rig.placeFails = !pinned;
        rig.Move(child, parent, 3);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(child, false);
        rig.Stop(parent, false);
        rig.Settle();
        CHECK(rig.Apply() == 2);
        rig.client.replication.Clear(rig.client.context);
        CHECK((rig.IsReleased(child) && rig.IsReleased(parent)));
        CHECK(rig.client.replication.ObjectCount() == 0);
    }
}

// 부모를 이미 놓았어도 그 부분에 붙는다. 그 부분을 이쪽 게임이 없앴으면 루트에 붙는다.
TEST(NetPlace_ReleasedParentsStillHaveParts) {
    ReplicationTypes types;
    for (const bool killed : {false, true}) {
        PlaceRig rig(types);
        const uint32 parent = rig.Add(0, 1);
        CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
        const ObjectHandle limb = rig.PartOf(parent, 2);
        rig.client.host.spawnError = ErrorCode::Busy;
        const uint32 rider = rig.Add();
        rig.Move(rider, parent, 3, true);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Pause(rider); // 받은 값이 부모를 가리킨 채로 둔다
        rig.Settle();
        rig.Stop(parent);
        rig.Settle();
        CHECK((rig.Apply() == 1 && rig.IsReleased(parent)));
        if (killed) {
            rig.client.host.LosePart(rig.RootOf(parent), limb);
        }

        rig.client.host.spawnError = ErrorCode::None;
        CHECK((rig.Apply() == 0 && rig.IsFinished(rider)));
        CHECK((rig.Local(rider) == PlaceSpot{.parent = parent, .value = 3}));
        CHECK(rig.client.replication.IsPlacementPartLost(rig.IdOf(rider)) == killed);
    }
}

} // namespace net_replication_place_release_tests_file
} // namespace rocks::net::test
