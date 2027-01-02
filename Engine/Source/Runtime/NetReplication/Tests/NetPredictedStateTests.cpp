#include "NetApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/FieldNotifications.h>
#include <Object/NetApplyContext.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>

// 예측하는 부분의 받은 값을 저장소에 두고, 예측을 고칠 때만 객체에 쓰는 것의
// 시험이다(Docs/Design/GameNetworking 9.22·9.23절).
namespace rocks::net::test {
namespace net_predicted_state_tests_file {

using namespace reflection_fixture;

struct Heard {
    Guid field;
    NetApplyKind kind = NetApplyKind::None;
};

struct Bed {
    explicit Bed(ReplicationTypes& types, Allocator* objects = nullptr) noexcept
        : server(types), client(types, {}, objects), root(server.Make<ReplicatedRunner>()) {
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
        id = Add(root);
        Send();
        const auto* here = Here();
        REQUIRE(here != nullptr);
        object = client.replication.Find(id);
        REQUIRE(client.registry.TrySubscribeAll(
            client.host.access, object,
            FieldChangeDelegate::CreateLambda([this](ObjectHandle, Guid field) noexcept {
                if (heardCount < MaxHeard) {
                    heard[heardCount++] = Heard{field, NetApplyContext::Current().kind};
                }
            })));
    }

    template <class T>
    NetObjectId Add(const RootRef<T>& added) noexcept {
        auto made = server.replication.Register({.root = added.Handle(), .controller = connection},
                                                server.context);
        CHECK(made);
        return made ? made.Value() : NetObjectId{};
    }

    void Send() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
    }

    void Predict() noexcept {
        const NetObjectReference parts[] = {{.object = id}};
        client.replication.SetPredicted(parts);
    }

    ReplicatedRunner& There() noexcept {
        return server.Get(root);
    }

    void Change(double speed, int32 stamina) noexcept {
        There().speed = Vec3d(speed, 0.0, 0.0);
        There().stamina = stamina;
        server.Mark(root.Handle(), "speed");
        server.Mark(root.Handle(), "stamina");
    }

    ReplicatedRunner* Here() noexcept {
        return client.Get<ReplicatedRunner>(id);
    }

    // 이쪽 코드가 쓴 것처럼 알린다.
    void Tell(StringView field) noexcept {
        CHECK(client.registry.Notify(client.host.access, object,
                                     NotifyTarget{server.FieldId(root.Handle(), field)}));
    }

    usize CountHeard(StringView field, NetApplyKind kind) noexcept {
        const Guid wanted = server.FieldId(root.Handle(), field);
        usize count = 0;
        for (usize at = 0; at < heardCount; ++at) {
            count += heard[at].field == wanted && heard[at].kind == kind ? 1 : 0;
        }

        return count;
    }

    static constexpr usize MaxHeard = 32;

    ServerSide server;
    ClientSide client;
    RootRef<ReplicatedRunner> root;
    uint32 connection = 0;
    NetObjectId id;
    ObjectHandle object;
    Heard heard[MaxHeard]{};
    usize heardCount = 0;
};

// 받은 예측 값은 고칠 때까지 객체에 쓰지 않는다. 나머지 필드는 바로 쓴다.
TEST(NetPredictedState_WaitsInTheStoreUntilTheReconcile) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Predict();
    const uint32 before = bed.client.replication.PredictedTick();
    CHECK(before == bed.client.replication.LastServerTick());
    bed.Change(5.0, 50);
    bed.There().score = 3;
    bed.server.Mark(bed.root.Handle(), "score");
    bed.Send();
    const ReplicatedRunner& here = *bed.Here();
    CHECK((here.speed.x == 0.0 && here.stamina == 100 && here.score == 3));
    CHECK((here.staminaCalls == 0 && bed.heardCount == 1));
    CHECK(bed.CountHeard("score", NetApplyKind::Update) == 1);
    const uint32 touched = bed.client.replication.PredictedTick();
    CHECK((touched > before && touched == bed.client.replication.LastServerTick()));

    // 예측하지 않는 필드만 바뀐 상태는 그 tick을 바꾸지 않는다.
    bed.There().score = 4;
    bed.server.Mark(bed.root.Handle(), "score");
    bed.Send();
    CHECK((here.score == 4 && bed.client.replication.PredictedTick() == touched));
    CHECK(bed.client.replication.LastServerTick() > touched);
    // 이미 예측하던 것을 다시 말해도 그대로다.
    bed.Predict();
    CHECK(bed.client.replication.PredictedTick() == touched);

    bed.heardCount = 0;
    CHECK(bed.client.replication.BeginReconcile(bed.client.context));
    CHECK((here.speed.x == 5.0 && here.stamina == 50));
    CHECK((here.staminaCalls == 0 && bed.heardCount == 0)); // 아직 알리지 않는다
    bed.client.replication.EndReconcile(bed.client.context);
    CHECK((here.staminaCalls == 1 && here.previousStamina == 100 && bed.heardCount == 2));
    CHECK(bed.CountHeard("speed", NetApplyKind::Reconcile) == 1);
    CHECK(bed.CountHeard("stamina", NetApplyKind::Reconcile) == 1);

    // 같은 값을 다시 쓰면 알릴 것이 없다.
    CHECK(bed.client.replication.BeginReconcile(bed.client.context));
    bed.client.replication.EndReconcile(bed.client.context);
    CHECK((here.staminaCalls == 1 && bed.heardCount == 2));
}

// 다시 돌린 결과가 앞의 예측과 같으면 조용하다. 도는 동안 쓴 것도 알리지 않는다.
TEST(NetPredictedState_TellsOnlyWhatTheRerunChanged) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Predict();
    ReplicatedRunner& here = *bed.Here();
    here.speed = Vec3d(8.0, 0.0, 0.0);
    here.stamina = 70;
    bed.Change(5.0, 90);
    bed.Send();
    CHECK(bed.client.replication.BeginReconcile(bed.client.context));
    CHECK((here.speed.x == 5.0 && here.stamina == 90));
    here.speed = Vec3d(8.0, 0.0, 0.0); // 다시 돌려 앞의 예측과 같아졌다
    here.stamina = 60;
    bed.Tell("speed");
    bed.Tell("stamina");
    CHECK(bed.heardCount == 0);
    bed.Tell("score"); // 예측하지 않는 필드의 것은 그대로 난다
    CHECK((bed.heardCount == 1 && bed.CountHeard("score", NetApplyKind::None) == 1));
    bed.client.replication.EndReconcile(bed.client.context);
    CHECK((here.staminaCalls == 1 && here.previousStamina == 70));
    CHECK((bed.heardCount == 2 && bed.CountHeard("stamina", NetApplyKind::Reconcile) == 1));
    bed.Tell("speed"); // 끝나면 막지 않는다
    CHECK(bed.heardCount == 3);
}

// 예측을 멈추면 미뤄 둔 값을 쓰고 보통 때처럼 알린다.
TEST(NetPredictedState_WritesWhatItHeldBackWhenItStops) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Predict();
    bed.Change(5.0, 50);
    bed.Send();
    const ReplicatedRunner& here = *bed.Here();
    CHECK(here.stamina == 100);
    bed.Predict(); // 그대로면 아무것도 쓰지 않는다
    (void)bed.client.replication.ApplyPending(bed.client.context, 0);
    CHECK(here.stamina == 100);
    bed.client.replication.SetPredicted({});
    CHECK(here.stamina == 100); // 통지가 나는 일은 적용에서 한다
    (void)bed.client.replication.ApplyPending(bed.client.context, 0);
    CHECK((here.speed.x == 5.0 && here.stamina == 50 && here.staminaCalls == 1));
    CHECK(bed.CountHeard("speed", NetApplyKind::Update) == 1);
    bed.Change(6.0, 40);
    bed.Send();
    CHECK((here.speed.x == 6.0 && here.stamina == 40 && here.staminaCalls == 2));
}

// 예측하는 상태의 크기는 가장 클 때의 것이다. 한 패킷에 드는지를 이것으로 정한다.
TEST(NetPredictedState_KnowsHowLargeItCanBe) {
    ReplicationTypes types;
    Bed bed(types);
    auto writer = bed.server.Make<ReplicatedWriter>();
    const NetObjectId plain = bed.Add(writer);
    const uint64 bits = bed.server.replication.PredictedBitsOf(bed.id);
    // 길이 32까지의 문자열과 정수 하나보다 크다.
    CHECK((bits > 32 * 8 + 32 && bits < 7'200));
    CHECK(bed.server.replication.PredictedBitsOf(plain) == 0);
    CHECK(bed.server.replication.PredictedBitsOf({}) == 0);
}

// 통지를 듣는 코드가 예측을 멈추게 해도 된다(접속을 끊을 때). 하던 일이 끝난 뒤에 멈춘다.
TEST(NetPredictedState_MayEndWhileItTells) {
    for (const bool reconciles : {false, true}) {
        ReplicationTypes types;
        Bed bed(types);
        bed.Predict();
        uint32 ended = 0;
        REQUIRE(bed.client.registry.TrySubscribeAll(
            bed.client.host.access, bed.object,
            FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
                ended += ended == 0 ? 1 : 0;
                bed.client.replication.EndPrediction();
            })));
        bed.Change(5.0, 50);
        if (!reconciles) {
            bed.There().score = 9;
            bed.server.Mark(bed.root.Handle(), "score");
        }

        bed.Send();
        const ReplicatedRunner& here = *bed.Here();
        CHECK((here.stamina == 100 && ended == (reconciles ? 0u : 1u)));
        if (reconciles) {
            CHECK(bed.client.replication.BeginReconcile(bed.client.context));
            bed.client.replication.EndReconcile(bed.client.context);
            CHECK((here.stamina == 50 && ended == 1));
        }

        // 그 뒤로는 받는 대로 쓴다.
        (void)bed.client.replication.ApplyPending(bed.client.context, 0);
        CHECK(here.stamina == 50);
        bed.Change(6.0, 40);
        bed.Send();
        CHECK((here.speed.x == 6.0 && here.stamina == 40));
    }
}

// 아직 없거나 이미 없어진 것을 예측한다고 해도 된다.
TEST(NetPredictedState_ToleratesPartsThatAreNotHere) {
    ReplicationTypes types;
    Bed bed(types);
    auto later = bed.server.Make<ReplicatedRunner>();
    const NetObjectId second = bed.Add(later);
    const NetObjectReference parts[] = {{.object = bed.id}, {.object = bed.id}, {.object = second}};
    bed.client.replication.SetPredicted(parts);
    bed.server.Get(later).stamina = 30;
    bed.server.Mark(later.Handle(), "stamina");
    bed.Send();
    // 처음 값은 예측할 것이 아니다.
    REQUIRE(bed.client.Get<ReplicatedRunner>(second) != nullptr);
    CHECK(bed.client.Get<ReplicatedRunner>(second)->stamina == 30);
    bed.client.replication.SetPredicted(parts);
    bed.server.Get(later).stamina = 20;
    bed.server.Mark(later.Handle(), "stamina");
    bed.Change(1.0, 10);
    bed.Send();
    CHECK(bed.client.Get<ReplicatedRunner>(second)->stamina == 30);

    bed.server.replication.Unregister(second);
    bed.Send();
    CHECK(bed.client.Get<ReplicatedRunner>(second) == nullptr);
    CHECK(bed.client.replication.BeginReconcile(bed.client.context));
    bed.client.replication.EndReconcile(bed.client.context);
    CHECK((bed.Here()->stamina == 10 && bed.Here()->staminaCalls == 1));
    bed.client.replication.SetPredicted({});
    (void)bed.client.replication.ApplyPending(bed.client.context, 0);
    CHECK(bed.Here()->staminaCalls == 1);
}

// 참조와 글자도 고칠 때 쓴다. 가리키는 객체가 나중에 와도 객체를 고치지 않는다.
TEST(NetPredictedState_HoldsReferencesToo) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Predict();
    auto ground = bed.server.Make<ReplicatedRunner>();
    REQUIRE(bed.There().note.TryAssign("on the lift"));
    bed.There().ground = WeakObjectRef<Object>(ground.Handle());
    bed.server.Mark(bed.root.Handle(), "note");
    bed.server.Mark(bed.root.Handle(), "ground");
    const NetObjectId groundId = bed.Add(ground);
    bed.Send();
    const ReplicatedRunner& here = *bed.Here();
    CHECK((here.note.IsEmpty() && here.ground.Handle().IsNull()));
    CHECK(bed.client.replication.BeginReconcile(bed.client.context));
    bed.client.replication.EndReconcile(bed.client.context);
    CHECK(here.note.View() == StringView("on the lift"));
    CHECK(!here.ground.Handle().IsNull());
    CHECK(here.ground.Handle() == bed.client.replication.Find(groundId));
}

// 메모리가 모자라 다 쓰지 못해도 나중에 다시 하면 되고, 알림은 겹치지 않는다.
TEST(NetPredictedState_CanBeTriedAgainWhenMemoryRunsOut) {
    ReplicationTypes types;
    bool hasRun = false;
    uint32 failures = 0;
    for (uint32 first = 1; !hasRun && first < 64; ++first) {
        ShortAllocator shortage(types.allocator);
        Bed bed(types, &shortage);
        bed.Predict();
        REQUIRE(bed.There().note.TryAssign("a note of thirty or so letters"));
        bed.server.Mark(bed.root.Handle(), "note");
        bed.Change(5.0, 50);
        bed.Send();
        shortage.Fail(first, true);
        const auto placed = bed.client.replication.BeginReconcile(bed.client.context);
        shortage.Stop();
        hasRun = static_cast<bool>(placed);
        failures += hasRun ? 0 : 1;
        CHECK((hasRun || placed.Error() == ErrorCode::OutOfMemory));
        bed.client.replication.EndReconcile(bed.client.context);
        CHECK(bed.client.replication.BeginReconcile(bed.client.context));
        bed.client.replication.EndReconcile(bed.client.context);
        const ReplicatedRunner& here = *bed.Here();
        CHECK(here.note.View() == bed.There().note.View());
        CHECK((here.speed.x == 5.0 && here.stamina == 50 && here.staminaCalls == 1));
        CHECK(bed.CountHeard("speed", NetApplyKind::Reconcile) == 1);
    }

    CHECK((hasRun && failures != 0));
}

// 담은 값은 서버가 보낸 것과 같은 정밀도다. 객체도 그 값이 된다.
TEST(NetPredictedState_CapturesWhatTheServerWouldSend) {
    ReplicationTypes types;
    Bed bed(types);
    const NetObjectReference part{.object = bed.id};
    NetClientReplication& client = bed.client.replication;
    NetPredictedState mine;
    CHECK(client.CapturePredicted(part, mine, bed.client.context).Error() == ErrorCode::NotFound);
    CHECK(client.FindMispredicted(part, mine, bed.client.context).Error() == ErrorCode::NotFound);
    bed.Predict();
    bed.Here()->speed = Vec3d(1.23456, 0.0, 0.0);
    bed.Here()->stamina = 90;
    auto settled = client.CapturePredicted(part, mine, bed.client.context);
    CHECK((settled && settled.Value()));
    CHECK((bed.Here()->speed.x != 1.23456 && math::Abs(bed.Here()->speed.x - 1.23456) < 0.01));
    settled = client.CapturePredicted(part, mine, bed.client.context);
    CHECK((settled && !settled.Value() && !mine.IsEmpty()));

    bed.Change(1.23456, 90);
    bed.Send();
    auto wrong = client.FindMispredicted(part, mine, bed.client.context);
    CHECK((wrong && wrong.Value().IsEmpty()));
    bed.Change(1.23456, 80);
    bed.Send();
    wrong = client.FindMispredicted(part, mine, bed.client.context);
    NetFieldMask stamina;
    stamina.Set(1);
    CHECK((wrong && wrong.Value() == stamina));

    StringBuilder<> text(types.allocator);
    CHECK(client.DescribePredicted(part, 1, &mine, text));
    CHECK(text.TryAppend(" / "));
    CHECK(client.DescribePredicted(part, 1, nullptr, text));
    CHECK(text.View() == StringView("90 / 80"));

    // 담은 것이 없으면 받은 것이 모두 다르다. 예측하지 않는 score는 들지 않는다.
    mine.Reset();
    stamina.Set(0);
    stamina.Set(2);
    stamina.Set(3);
    wrong = client.FindMispredicted(part, mine, bed.client.context);
    CHECK((wrong && wrong.Value() == stamina));
}

// 참조는 이쪽에서 가리키는 객체로 견준다. 보낼 수 없는 값은 무엇과도 같지 않다.
TEST(NetPredictedState_ComparesReferencesAsTheyAreHere) {
    ReplicationTypes types;
    Bed bed(types);
    const NetObjectReference part{.object = bed.id};
    NetClientReplication& client = bed.client.replication;
    bed.Predict();
    auto ground = bed.server.Make<ReplicatedRunner>();
    const NetObjectId groundId = bed.Add(ground);
    bed.There().ground = WeakObjectRef<Object>(ground.Handle());
    bed.server.Mark(bed.root.Handle(), "ground");
    bed.Send();
    NetPredictedState mine;
    const auto isWrong = [&](usize field) noexcept {
        CHECK(client.CapturePredicted(part, mine, bed.client.context));
        const auto wrong = client.FindMispredicted(part, mine, bed.client.context);
        CHECK(wrong);
        return wrong && wrong.Value().Test(field);
    };
    constexpr usize Note = 2;
    constexpr usize Ground = 3;
    CHECK(isWrong(Ground));
    bed.Here()->ground = WeakObjectRef<Object>(client.Find(groundId));
    CHECK(!isWrong(Ground));
    // 이쪽에만 있는 객체는 서버가 말할 수 없으므로 null과 같다.
    bed.Here()->ground = WeakObjectRef<Object>();
    CHECK(isWrong(Ground));

    CHECK(!isWrong(Note));
    REQUIRE(bed.Here()->note.TryAssign("a note that is longer than thirty two bytes"));
    CHECK(isWrong(Note));
    REQUIRE(bed.Here()->note.TryAssign(""));
    CHECK(!isWrong(Note));
}

} // namespace net_predicted_state_tests_file
} // namespace rocks::net::test
