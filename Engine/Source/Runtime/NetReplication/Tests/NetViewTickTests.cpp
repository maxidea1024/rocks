#include "NetApplyTestSupport.h"

#include "../Private/NetTimedFields.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <TestSupport/NFailAllocator.h>

// 보는 시각에 맞춰 쓰는 필드(NetAtViewTime)의 시험이다(Docs/Design/GameNetworking 9.25절).
namespace rocks::net::test {
namespace net_view_tick_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

namespace {

struct Bed {
    explicit Bed(ReplicationTypes& types, bool controls = false) noexcept
        : server(types), client(types), root(server.Make<ReplicatedShown>()) {
        There().shots = 1;
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
        id = Add(root, controls ? connection : 0);
        // 처음 받은 값은 아직 보지 않는 tick의 것이어도 기다리지 않는다.
        client.replication.SetViewTick(1);
        Send();
        REQUIRE(Here() != nullptr);
    }

    template <class T>
    NetObjectId Add(const RootRef<T>& added, uint32 controller = 0) noexcept {
        auto made = server.replication.Register({.root = added.Handle(), .controller = controller},
                                                server.context);
        CHECK(made);
        return made ? made.Value() : NetObjectId{};
    }

    // 서버의 tick 하나를 보내고 그 tick을 돌려준다.
    uint32 Send() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
        Apply();
        return client.replication.LastServerTick();
    }

    void Apply() noexcept {
        (void)client.replication.ApplyPending(client.context, 0);
    }

    void View(uint32 tick) noexcept {
        client.replication.SetViewTick(tick);
        Apply();
    }

    uint32 Shoot(int32 shots) noexcept {
        There().shots = shots;
        server.Mark(root.Handle(), "shots");
        return Send();
    }

    ReplicatedShown& There() noexcept {
        return server.Get(root);
    }

    ReplicatedShown* Here() noexcept {
        return client.Get<ReplicatedShown>(id);
    }

    NetStateRef Ref() const noexcept {
        return client.replication.StateOf(id);
    }

    void AimAt(ObjectHandle target) noexcept {
        There().aim = WeakObjectRef<Object>(target);
        server.Mark(root.Handle(), "aim");
    }

    ServerSide server;
    ClientSide client;
    RootRef<ReplicatedShown> root;
    uint32 connection = 0;
    NetObjectId id;
};

} // namespace

// 새 값을 실은 tick을 볼 때 쓰고 그때 알린다. 나머지 필드는 바로 쓴다.
TEST(NetViewTick_WaitsUntilTheTickIsShown) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    CHECK((here.shots == 1 && here.score == 0));
    const int32 calls = here.shotCalls;
    bed.There().score = 7;
    bed.server.Mark(bed.root.Handle(), "score");
    CHECK(bed.There().pose.TryAssign("aiming"));
    bed.server.Mark(bed.root.Handle(), "pose");
    const uint32 tick = bed.Shoot(2);
    CHECK((here.shots == 1 && here.pose.IsEmpty() && here.score == 7 && here.shotCalls == calls));
    bed.View(tick - 1);
    CHECK((here.shots == 1 && here.pose.IsEmpty() && here.shotCalls == calls));
    bed.View(tick);
    CHECK((here.shots == 2 && here.pose.View() == "aiming"));
    CHECK((here.shotCalls == calls + 1 && here.previousShots == 1));
    bed.View(tick + 1);
    CHECK(here.shotCalls == calls + 1);

    // 늦게 온 것은 이미 본 tick의 값이라 바로 쓴다.
    bed.client.replication.SetViewTick(tick + 5);
    CHECK(bed.Shoot(3) <= tick + 5);
    CHECK((here.shots == 3 && here.shotCalls == calls + 2 && here.previousShots == 2));
}

// tick마다의 값을 차례로 보이고, 여럿을 한 번에 지나면 마지막 것만 쓴다.
TEST(NetViewTick_ShowsEachTickInOrder) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    uint32 first = 0;
    for (int32 step = 0; step < 6; ++step) {
        const uint32 tick = bed.Shoot(10 + step);
        first = step == 0 ? tick : first;
        CHECK(tick == first + static_cast<uint32>(step));
    }

    const int32 calls = here.shotCalls;
    for (int32 step = 0; step < 3; ++step) {
        bed.View(first + static_cast<uint32>(step));
        CHECK((here.shots == 10 + step && here.shotCalls == calls + step + 1));
    }

    bed.View(first + 5);
    CHECK((here.shots == 15 && here.shotCalls == calls + 4 && here.previousShots == 12));
}

// 보는 시각이 없으면 받은 대로 쓰고, 기다리던 것도 쓴다.
TEST(NetViewTick_WritesAtOnceWithoutAView) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    (void)bed.Shoot(2);
    (void)bed.Shoot(3);
    CHECK(here.shots == 1);
    bed.View(0);
    CHECK((here.shots == 3 && here.previousShots == 1));
    (void)bed.Shoot(4);
    CHECK(here.shots == 4);
}

// 바뀐 멤버만 온 struct도 tick마다의 모양 그대로 보인다.
TEST(NetViewTick_KeepsEveryMemberOfAStruct) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    bed.There().hit.damage = 5;
    bed.server.Mark(bed.root.Handle(), "hit");
    const uint32 tick = bed.Send();
    bed.There().hit.point = Vec3(4.0F, 0.0F, 0.0F);
    CHECK(bed.There().hit.bones.TryPushBack(9));
    bed.server.Mark(bed.root.Handle(), "hit");
    CHECK(bed.Send() == tick + 1);
    CHECK((here.hit.damage == 0 && here.hit.bones.IsEmpty()));
    bed.View(tick);
    CHECK((here.hit.damage == 5 && here.hit.point.x == 0.0F && here.hit.bones.IsEmpty()));
    bed.View(tick + 1);
    CHECK((here.hit.damage == 5 && here.hit.point.x == 4.0F && here.hit.bones.Size() == 1));
}

// 기다리는 동안 보이는 값이 가리키던 객체가 생기거나 없어져도 그 값으로 다시 쓴다.
TEST(NetViewTick_FollowsWhatTheShownValuePointsAt) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    auto early = bed.server.Make<ReplicatedWriter>();
    auto late = bed.server.Make<ReplicatedWriter>();
    const NetObjectId lateId = bed.Add(late);
    bed.AimAt(early.Handle());
    const uint32 tick = bed.Send();
    bed.View(tick);
    CHECK(here.aim.Handle().IsNull()); // 아직 등록하지 않았다
    bed.AimAt(late.Handle());
    CHECK(bed.Send() == tick + 1);
    CHECK(here.aim.Handle().IsNull());

    bed.View(tick + 1);
    CHECK(here.aim.Handle() == bed.client.replication.Find(lateId));
    bed.AimAt({});
    CHECK(bed.Send() == tick + 2);
    CHECK(here.aim.Handle() == bed.client.replication.Find(lateId));
    // 저장소의 값은 이미 null이지만 보이는 값은 late를 가리켰다.
    bed.server.replication.Unregister(lateId);
    (void)bed.Send();
    CHECK(here.aim.Handle().IsNull());
    bed.View(tick + 2);
    CHECK(here.aim.Handle().IsNull());
}

// 예측하는 부분은 기다리지 않는다. 예측을 시작하면 기다리던 것도 쓴다.
TEST(NetViewTick_PredictedPartsDoNotWait) {
    ReplicationTypes types;
    Bed bed(types, true);
    const ReplicatedShown& here = *bed.Here();
    bed.There().charge = 3;
    bed.server.Mark(bed.root.Handle(), "charge");
    (void)bed.Shoot(2);
    // 조종하는 객체의 Predicted 필드는 예측이 시작할 값이라 기다리지 않는다.
    CHECK((here.shots == 1 && here.charge == 3));
    const NetObjectReference parts[] = {{.object = bed.id}};
    bed.client.replication.SetPredicted(parts);
    bed.Apply();
    CHECK((here.shots == 2 && here.charge == 3));
    bed.There().charge = 4;
    bed.server.Mark(bed.root.Handle(), "charge");
    (void)bed.Shoot(3);
    CHECK((here.shots == 3 && here.charge == 3)); // Predicted는 고칠 때 쓴다

    bed.client.replication.SetPredicted({});
    bed.Apply();
    CHECK(here.charge == 4);
    (void)bed.Shoot(4);
    CHECK(here.shots == 3);
}

// 조종하게 되면 기다리던 것을 쓴다.
TEST(NetViewTick_TakingControlEndsTheWait) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    bed.There().charge = 3;
    bed.server.Mark(bed.root.Handle(), "charge");
    (void)bed.Shoot(2);
    CHECK((here.shots == 1 && here.charge == 0));
    CHECK(bed.server.replication.SetController(bed.id, bed.connection));
    (void)bed.Send();
    CHECK((here.shots == 2 && here.charge == 3));
}

// 놓는 객체에는 놓기 앞에 마지막 값을 쓴다. 없애는 객체는 기다리지 않는다.
TEST(NetViewTick_ReleasedObjectsGetTheLastValue) {
    ReplicationTypes types;
    for (const bool destroys : {false, true}) {
        Bed bed(types);
        const ObjectHandle object = bed.client.replication.Find(bed.id);
        (void)bed.Shoot(2);
        (void)bed.Shoot(3);
        CHECK(bed.Here()->shots == 1);
        if (destroys) {
            bed.server.replication.Unregister(bed.id);
        } else {
            bed.server.replication.StopReplication(bed.id, bed.server.context);
        }

        (void)bed.Send();
        CHECK(bed.Here() == nullptr);
        if (!destroys) {
            auto kept =
                bed.client.registry.Resolve<ReplicatedShown>(bed.client.host.access, object);
            REQUIRE(kept);
            CHECK(kept.Value().Get().Value()->shots == 3);
        }

        bed.View(0); // 버린 상태를 건드리지 않는다
    }
}

// 너무 오래 보지 않으면 가장 낡은 것부터 넘어간다.
TEST(NetViewTick_ShowsTheOldestThatIsKept) {
    ReplicationTypes types;
    Bed bed(types);
    const ReplicatedShown& here = *bed.Here();
    constexpr auto Most = static_cast<int32>(NetTimedFields::MaxSteps);
    for (int32 step = 1; step <= Most; ++step) {
        (void)bed.Shoot(1 + step);
        CHECK(here.shots == 1);
    }

    (void)bed.Shoot(2 + Most);
    CHECK(here.shots == 2);
    const uint32 tick = bed.Shoot(3 + Most);
    CHECK(here.shots == 3);
    bed.View(tick);
    CHECK(here.shots == 3 + Most);
}

// 둘 메모리가 없으면 바로 쓴다. 값을 잃거나 순서를 어기지 않는다.
TEST(NetViewTick_WritesAtOnceWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200; ++attempt) {
        Bed bed(types);
        ScopedNetAllocatorOverride scope(failing);
        const auto keep = [&](NetTimedFields& timed, uint32 tick) noexcept {
            const NetSchema& schema = bed.client.replication.Store().Type(bed.Ref())->Schema();
            auto value = schema.CopyValue(0, bed.client.replication.Store().State(bed.Ref()));
            return value && timed.Keep(bed.Ref(), 0, 1, tick, Move(value.Value())) !=
                                NetTimedFields::Kept::No;
        };
        NetTimedFields timed;
        failing.FailOnAttempt(attempt);
        bool isKept = true;
        for (uint32 tick = 1; isKept && tick <= 20; ++tick) {
            isKept = keep(timed, tick);
        }

        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK((isKept == !failed || !timed.IsEmpty()));
        // 실패한 뒤에도 쓸 수 있다.
        CHECK(keep(timed, 30));
        CHECK(timed.Find(bed.Ref(), 0) != nullptr);
        uint32 visits = 0;
        timed.Advance(30, [&](uint32 owner, NetStateRef ref, uint32 field) noexcept {
            CHECK((owner == 1 && ref == bed.Ref() && field == 0));
            ++visits;
        });
        CHECK((visits == 1 && timed.IsEmpty()));
        if (!failed) {
            break;
        }

        ++failures;
    }

    CHECK(failures >= 3);
}

// 읽는 동안 메모리가 모자라도 값은 온다. 기다리지 못할 뿐이다.
TEST(NetViewTick_ReadsWithoutMemoryToWait) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    uint32 early = 0;
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished; ++attempt) {
        REQUIRE(attempt < 60);
        Bed bed(types);
        bed.There().shots = 2;
        bed.server.Mark(bed.root.Handle(), "shots");
        bed.server.Pass();
        TestPacket packet;
        WritePacket(bed.server, bed.connection, packet);
        ScopedNetAllocatorOverride scope(failing);
        failing.FailOnAttempt(attempt);
        const ErrorCode read = ReadPacket(bed.client, packet.Body());
        isFinished = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (read != ErrorCode::None) {
            CHECK(read == ErrorCode::OutOfMemory);
            continue;
        }

        bed.Apply();
        early += bed.Here()->shots == 2 ? 1 : 0;
        CHECK((isFinished ? bed.Here()->shots == 1 : bed.Here()->shots <= 2));
        bed.View(bed.client.replication.LastServerTick());
        CHECK((bed.Here()->shots == 2 && bed.Here()->previousShots == 1));
    }

    CHECK(early >= 1);
}

} // namespace net_view_tick_tests_file
} // namespace rocks::net::test
