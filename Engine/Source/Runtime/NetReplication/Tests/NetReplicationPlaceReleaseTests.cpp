#include "NetPlaceTestSupport.h"

#include <Base/InitializerList.h>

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
    rig.Stop(child);
    rig.Stop(grandchild);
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
        rig.Stop(first);
        rig.Stop(second);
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

// 끝낸 것끼리 서로를 가리키면 새 값이 오지 않는다. 하나를 끝낼 때의 자리에 두어 푼다.
TEST(NetPlace_ReleasedCyclesOpen) {
    ReplicationTypes types;
    for (const bool started : {false, true}) {
        PlaceRig rig(types);
        const uint32 first = rig.Add(0, 1);
        const uint32 second = rig.Add(0, 2);
        if (started) {
            CHECK(rig.Exchange() == ErrorCode::None);
        }

        // 서버에는 없는 배치다. 받는 쪽만 본다.
        rig.Move(first, second, 3);
        rig.Move(second, first, 4);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(first);
        rig.Stop(second);
        rig.Settle();
        (void)rig.Apply();
        (void)rig.Apply(PlaceRig::LimitMs);
        CHECK(rig.Apply() == 0);
        CHECK((rig.IsReleased(first) && rig.IsReleased(second)));
        CHECK((started || rig.Local(first) == Final(3)));
        CHECK((started || rig.Local(second) == rig.Server(second)));
        CHECK(rig.Count("final:1") + rig.Count("final:2") == (started ? 0u : 1u));
    }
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

} // namespace net_replication_place_release_tests_file
} // namespace rocks::net::test
