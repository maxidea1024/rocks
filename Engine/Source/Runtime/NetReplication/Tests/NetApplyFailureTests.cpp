#include "NetApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <Object/NetApplyContext.h>

// 새 객체를 끝내다가 막히거나 실패하거나 앞의 코드가 뒤의 객체를 없앤 때, 그리고 객체가 값을 받지
// 않는 때의 순서와 통지를 본다(Docs/Design/GameNetworking 6.19절).
namespace rocks::net::test {
namespace net_apply_failure_tests_file {

using namespace reflection_fixture;

// 만들지 못한 부분 때문에 기다리는 새 객체 하나다. 부분을 만들 수 있게 되면 끝난다.
struct Waiting {
    explicit Waiting(ApplyRig& rig_) noexcept : rig(rig_), id(rig_.Add()) {
        (void)rig.AddPart(id);
        REQUIRE(rig.Server(id).SetCharge(4));
        rig.client.host.subobjectError = ErrorCode::OutOfMemory;
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("spawn:1 "));
        // 끝내는 동안 받은 값을 setter 없이 덮는다.
        rig.onEvent = ApplyRig::Hook::CreateLambda([this](const ApplyEvent& event) noexcept {
            if (event.Is("finish", 1)) {
                rig.Client(1)->charge = 9;
            }
        });
    }

    // 고정한 채로 끝낼 수 있게 한다.
    Result<EncodePin> Pin() noexcept {
        rig.client.host.subobjectError = ErrorCode::None;
        return rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    }

    void Stop() noexcept {
        rig.server.replication.StopReplication(id, rig.server.context);
        for (uint32 round = 0; round < 3; ++round) {
            CHECK(rig.Exchange() == ErrorCode::None);
        }
    }

    ApplyRig& rig;
    NetObjectId id;
};

// 이번 State frame의 뒤에 틀린 것을 붙여 넣는다.
void ReadBroken(ApplyRig& rig) noexcept {
    rig.server.Pass();
    uint8 body[NetMaxBodyBytes]{};
    NetPacketWriter packet(Span<uint8>(body), TestLedgerItems);
    CHECK(!rig.server.replication.WriteState(rig.connection, packet, rig.server.context));
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    REQUIRE(frames.Next(frame));
    uint8 wrong[NetMaxBodyBytes + 2]{};
    for (usize index = 0; index < frame.content.Size(); ++index) {
        wrong[index] = frame.content[index];
    }

    wrong[frame.content.Size()] = 0xFF;
    wrong[frame.content.Size() + 1] = 0xFF;
    NetBitReader reader(Span<const uint8>(wrong, frame.content.Size() + 2));
    CHECK(!rig.client.replication.ReadState(reader, rig.client.context));
}

// 덮인 첫 값을 바로 되돌리지 못하면, 되돌린 뒤에 한 번 알린다. 그 전에는 이쪽 코드가 쓴 값이 있다.
TEST(NetApply_RestoredValuesAreToldAfterTheWrite) {
    ReplicationTypes types;
    ApplyRig rig(types);
    Waiting waiting(rig);
    auto pin = waiting.Pin();
    REQUIRE(pin);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 1);
    CHECK(rig.Traced("part:11 finish:1 finishPart:1 "));
    CHECK(rig.Client(1)->charge == 9);
    // 아직 고정돼 있다.
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 1);
    CHECK(rig.Traced(""));
    pin.Value().Reset();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("*Heard.charge:1 *On.charge:1 "));
    CHECK(rig.Client(1)->charge == 4);
    CHECK(rig.client.stats.Total(StatReplInitialOverwritten) == 1);
}

// 되돌리지 못한 채 놓으면 알리지 않는다. 남은 것은 이쪽 코드가 쓴 값이다.
TEST(NetApply_ValuesThatCannotBeRestoredAreNotTold) {
    ReplicationTypes types;
    ApplyRig rig(types);
    Waiting waiting(rig);
    waiting.Stop();
    auto pin = waiting.Pin();
    REQUIRE(pin);
    LogCounter logs(types.allocator);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("part:11 finish:1 finishPart:1 detach:1 "));
    CHECK((rig.Client(1)->charge == 9 && logs.errors == 1));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
}

// 있던 객체의 필드도 같다. 대상이 시작하지 못해 null을 써야 하는데 쓰지 못하면, 쓴 뒤에 알린다.
TEST(NetApply_LostTargetsAreToldAfterTheWrite) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    rig.Server(id).leader = WeakObjectRef<Object>(rig.ServerHandle(id));
    rig.server.Mark(rig.ServerHandle(id), "leader");
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 *On.leader:1 "));
    const NetObjectId bad = rig.Add();
    rig.Server(id).leader = WeakObjectRef<Object>(rig.ServerHandle(bad));
    rig.server.Mark(rig.ServerHandle(id), "leader");
    Optional<EncodePin> pin;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("finish", 2)) {
            auto made =
                rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
            REQUIRE(made);
            pin.Emplace(Move(made.Value()));
        } else if (event.name == "On.leader") {
            CHECK(event.self->leader.Handle().IsNull());
        }
    });
    rig.client.host.finishError = ErrorCode::InvalidArgument;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:2 finish:2 "));
    pin.Reset();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("On.leader:1 "));
}

// 앞의 객체나 부분이 시작하지 못해도, 그것을 가리키는 뒤의 새 객체와 부분은 같은 frame에 끝난다.
TEST(NetApply_FailedStartsDoNotDelayTheRest) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId bad = rig.Add();
    const NetObjectId next = rig.Add();
    const NetObjectId last = rig.Add();
    const auto lead = [&](NetObjectId from, NetObjectId to) noexcept {
        rig.Server(from).leader = WeakObjectRef<Object>(rig.ServerHandle(to));
        REQUIRE(rig.Server(from).SetPower(2));
    };
    lead(next, bad);
    lead(last, next);
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.name == "finish") {
            const bool fails = event.label != 3;
            rig.client.host.finishError = fails ? ErrorCode::InvalidArgument : ErrorCode::None;
        } else if (event.self != nullptr) {
            CHECK(event.self->leader.Handle().IsNull());
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 spawn:2 spawn:3 finish:1 finish:2 finish:3 *On.power:3 "));
    CHECK((rig.client.stats.Total(StatReplFinishFailed) == 2 &&
           rig.client.stats.Total(StatReplApplyRetry) == 0));
    const RegistryHost::GivenUp& given = rig.client.host.lastGivenUp;
    CHECK((rig.client.host.givenUp == 2 && given.id == next && !given.owned));
    CHECK((given.error == ErrorCode::InvalidArgument &&
           given.type == TypeIdOf<ApplyRig::Listener>()));

    // 비우면 풀지 못한 참조도 없다.
    CHECK(rig.client.stats.Value(StatReplUnresolvedRefs) == 1.0);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.client.stats.Value(StatReplUnresolvedRefs) == 0.0);
}

TEST(NetApply_FailedPartsDoNotDelayOtherParts) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add(2);
    ApplyRig::Listener& first = rig.AddPart(id);
    ApplyRig::Listener& second = rig.AddPart(id);
    // 하나는 끝내다 없어지는 기본 부분을, 하나는 시작하지 못하는 앞 부분을 가리킨다.
    first.leader = WeakObjectRef<Object>(rig.server.replication.Parts(id)[1].object);
    REQUIRE(first.SetPower(1));
    second.leader = WeakObjectRef<Object>(first.Handle());
    REQUIRE(second.SetPower(2));
    rig.client.host.lost.Set(1);
    uint32 parts = 0;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.name == "finishPart") {
            rig.client.host.finishSubobjectError =
                ++parts == 1 ? ErrorCode::InvalidArgument : ErrorCode::None;
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 part:11 part:12 finish:1 finishPart:1 finishPart:1 *On.power:12 "));
    const ApplyRig::Listener* made = rig.Client(12);
    REQUIRE(made != nullptr);
    CHECK(made->leader.Handle().IsNull());
    CHECK(rig.client.stats.Total(StatReplApplyRetry) == 0);
}

// 다른 객체의 코드가 아직 끝내지 않은 새 객체를 없앴다. host가 가리고, 실패로 치지 않는다.
TEST(NetApply_ObjectsEndedByOthersAreNotStarted) {
    ReplicationTypes types;
    for (const bool waits : {false, true}) {
        ApplyRig rig(types);
        const NetObjectId first = rig.Add();
        const NetObjectId second = rig.Add();
        REQUIRE(rig.Server(first).SetPower(1));
        REQUIRE(rig.Server(second).SetPower(2));
        if (waits) {
            (void)rig.AddPart(second);
            rig.client.host.subobjectError = ErrorCode::OutOfMemory;
        }

        LogCounter logs(types.allocator);
        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            if (event.Is(waits ? "On.power" : "finish", 1)) {
                rig.client.host.Lose(rig.ClientHandle(2));
            }
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(waits ? "spawn:1 spawn:2 finish:1 *On.power:1 "
                               : "spawn:1 spawn:2 finish:1 finish:2 *On.power:1 "));
        rig.client.host.subobjectError = ErrorCode::None;
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
        CHECK((rig.Traced(waits ? "finish:2 " : "") && logs.errors == 0 && logs.warnings == 0));
        CHECK(rig.client.stats.Total(StatReplFinishFailed) == 0);
        rig.server.replication.Unregister(second);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("destroy:2 "));
    }
}

// 객체가 받지 않은 첫 값은 덮였다고 보지 않는다. 처음부터 이쪽 값이다.
TEST(NetApply_RejectedFirstValuesAreNotRestored) {
    SystemAllocator system;
    ReplicationTypes types;
    ShortAllocator own(system);
    own.error = ErrorCode::Unsupported; // 메모리가 아닌 오류라 다시 하지 않는다
    ApplyRig rig(types, &own);
    const NetObjectId id = rig.Add();
    rig.SetItems(id, Span<const int32>({1, 2}));
    LogCounter logs(types.allocator);
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("spawn", 1)) {
            own.Fail(1, true);
        } else if (event.Is("finish", 1)) {
            own.Stop();
            REQUIRE(rig.Client(1)->items.TryPushBack(9));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 "));
    const NetList<int32>& items = rig.Client(1)->items;
    CHECK((items.Size() == 1 && items[0] == 9));
    CHECK((rig.client.stats.Total(StatReplApplyRejected) == 1 &&
           rig.client.stats.Total(StatReplInitialOverwritten) == 0));
    CHECK((logs.warnings == 0 && logs.errors == 1));

    // 다음 값은 그대로 온다.
    REQUIRE(rig.Server(id).items.TryPushBack(3));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.items:1 On.items:1 "));
    CHECK((items.Size() == 3 && items[2] == 3));
}

// 중간까지 쓴 뒤 다시 해도 안 되는 오류가 나면, 바뀐 만큼을 한 번 알리고 더 쓰지 않는다.
TEST(NetApply_HalfWrittenRejectionsAreToldOnce) {
    SystemAllocator system;
    ReplicationTypes types;
    constexpr int32 Links = 40;
    uint32 partial = 0;
    bool reached = true;
    for (uint32 attempt = 1; reached; ++attempt) {
        ShortAllocator own(system);
        own.error = ErrorCode::Unsupported;
        ApplyRig rig(types, &own);
        rig.shortage = &own;
        const NetObjectId id = rig.Add();
        auto target = rig.server.Make<ReplicatedWriter>();
        REQUIRE(rig.server.replication.Register({.root = target.Handle()}, rig.server.context));
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.trace.Clear();
        for (int32 key = 0; key < Links; ++key) {
            rig.AddLink(id, key, target.Handle());
        }

        TestPacket packet;
        rig.Write(packet);
        own.Fail(attempt, true);
        CHECK(rig.Read(packet) == ErrorCode::None);
        reached = own.Attempts() >= attempt;
        own.Stop();
        const usize written = rig.Client(1)->links.Count();
        partial += written != 0 && written != Links ? 1 : 0;
        CHECK((reached || written == Links));
        CHECK(rig.Traced(written == 0 ? "" : "Heard.links:1 On.links:1 "));
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
        CHECK((rig.Traced("") && rig.Client(1)->links.Count() == written));
        CHECK(rig.client.stats.Total(StatReplApplyRejected) == (reached ? 1 : 0));
    }

    CHECK(partial > 1);
}

// 이전 값을 복사할 수 없어도 받은 값은 쓴다. 함수는 빈 값을 받고, 문맥이 이전 값을 모른다고 알린다.
TEST(NetApply_ValuesThatCannotBeCopiedAreStillWritten) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    ReplicatedCargo crate;
    crate.weight = 1;
    REQUIRE(rig.Server(id).crates.TryPushBack(crate));
    rig.Server(id).cargo.weight = 1;
    rig.server.Mark(rig.ServerHandle(id), "cargo");
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    LogCounter logs(types.allocator);
    uint32 lost = 0;
    for (const bool stubborn : {true, true, false}) {
        ApplyRig::Listener& copy = *rig.Client(1);
        const int32 before = copy.cargo.weight;
        copy.cargo.seal.stubborn = stubborn;
        REQUIRE(copy.crates.TryModify(
            0, [&](ReplicatedCargo& value) noexcept { value.seal.stubborn = stubborn; }));
        rig.Server(id).cargo.weight = before + 1;
        rig.server.Mark(rig.ServerHandle(id), "cargo");
        REQUIRE(rig.Server(id).crates.TryModify(
            0, [&](ReplicatedCargo& value) noexcept { value.weight = before + 1; }));
        uint32 calls = 0;
        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            ++calls;
            const NetApplyContext& context = NetApplyContext::Current();
            CHECK((context.previous == nullptr) == stubborn);
            if (event.name == "On.cargo") {
                CHECK(event.call->previous == (stubborn ? 0 : before));
            } else if (event.name == "On.crates") {
                const auto& changes = *event.call->crates;
                CHECK((changes.wholeChanged == stubborn &&
                       changes.previous.Size() == (stubborn ? 0u : 1u)));
                CHECK(changes.changed.Size() == (stubborn ? 0u : 1u));
            }
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("Heard.cargo:1 On.cargo:1 Heard.crates:1 On.crates:1 "));
        CHECK(
            (calls == 4 && copy.cargo.weight == before + 1 && copy.crates[0].weight == before + 1));
        lost += stubborn ? 2 : 0;
        CHECK(rig.client.stats.Total(StatReplPreviousLost) == lost);
        CHECK(logs.errors == 2); // 필드마다 한 번이다
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    }
}

// 알리지 못한 이전 값의 소멸자는 게임 코드다. 읽는 동안이 아니라 host에 알린 뒤에 돈다.
TEST(NetApply_PreviousValuesOutliveTheRead) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetPower(1));
    ApplyRig::Listener& part = rig.AddPart(id);
    REQUIRE(part.SetPower(1));
    part.cargo.weight = 2;
    rig.server.Mark(part.Handle(), "cargo");
    rig.Server(id).cargo.weight = 2;
    rig.server.Mark(rig.ServerHandle(id), "cargo");
    (void)rig.AddPart(id); // 이것을 만들지 못해 기다린다
    struct Order {
        ApplyRig& rig;
        uint32 calls = 0;
        uint32 early = 0;
        bool ending = false;
    };
    Order order{rig};
    const auto seal = [&](uint32 label) noexcept {
        ReplicatedSeal& held = rig.Client(label)->cargo.seal;
        held.user = &order;
        held.onDestroy = [](void* user) noexcept {
            auto& seen = *static_cast<Order*>(user);
            ++seen.calls;
            const RegistryHost& host = seen.rig.client.host;
            seen.early += seen.ending && host.destroyed + host.subobjectsDestroyed == 0 ? 1 : 0;
        };
    };
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("spawn", 1)) {
            seal(1);
        } else if (event.Is("part", 11)) {
            seal(11);
            rig.client.host.subobjectError = ErrorCode::OutOfMemory;
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 part:11 "));
    order.ending = true;
    order.calls = 0;
    REQUIRE(rig.server.replication.RemoveSubobject(part.Handle()));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("destroyPart:1 "));
    CHECK((order.calls == 2 && order.early == 0)); // 부분의 것과 그 사본이다

    // 틀린 것이 뒤에 붙은 frame이면 비울 때까지 host에 알리지 않는다. 알리는 것은 한 번이다.
    rig.client.host.subobjectsDestroyed = 0;
    order.calls = 0;
    rig.server.replication.Unregister(id);
    ReadBroken(rig);
    CHECK((order.calls == 0 && rig.Traced("")));
    rig.client.replication.Clear(rig.client.context);
    CHECK((rig.Traced("destroy:1 ") && order.calls == 2 && order.early == 0));
}

// 만들었지만 다 쓰지 못한 부분이 있는 채로 놓는다. 실패 상태면 그 부분을 없애고, 아니면 끝낸다.
TEST(NetApply_UnwrittenPartsAreFinishedOrDestroyed) {
    ReplicationTypes types;
    enum class Ending : uint8 {
        Finished,
        Failed,
        Rejected,
    };
    for (const Ending ending : {Ending::Finished, Ending::Failed, Ending::Rejected}) {
        ApplyRig rig(types);
        const NetObjectId id = rig.Add();
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.trace.Clear();
        REQUIRE(rig.AddPart(id).SetCharge(3));
        Optional<EncodePin> pin;
        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            if (event.name == "part") {
                auto made =
                    rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(11));
                REQUIRE(made);
                pin.Emplace(Move(made.Value()));
            }
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.server.replication.StopReplication(id, rig.server.context);
        for (uint32 round = 0; round < 3; ++round) {
            CHECK(rig.Exchange() == ErrorCode::None);
        }

        CHECK(rig.Traced("part:11 "));
        LogCounter logs(types.allocator);
        if (ending == Ending::Failed) {
            rig.client.host.finishSubobjectError = ErrorCode::InvalidArgument;
        } else if (ending == Ending::Rejected) {
            CHECK(!rig.client.replication.ReadMessage(Span<const uint8>(), rig.client.context));
        }

        rig.client.replication.Clear(rig.client.context);
        CHECK(rig.Traced(ending == Ending::Rejected ? "destroyPart:1 detach:1 "
                                                    : "finishPart:1 detach:1 "));
        CHECK((rig.client.host.detached == 1 && rig.client.host.destroyed == 0));
        // 시작하지 못한 부분은 없어졌으므로 쓰지 못한 값도 없다. 실패만 남긴다.
        CHECK(logs.errors == 1);
        CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) ==
              (ending == Ending::Failed ? 0 : 1));
        CHECK(rig.client.replication.ObjectCount() == 0);
        pin.Reset();
    }
}

// 번호를 다시 쓰는 생성 앞에서 묶음을 끊은 뒤에 나머지가 틀렸다. 앞부분은 한 번 적용하고 알렸고, 그
// 뒤로는 아무것도 하지 않는다.
TEST(NetApply_BrokenFramesKeepTheGroupBeforeTheBreak) {
    ReplicationTypes types;
    ApplyRig rig(types, nullptr, {.maxObjects = 2});
    const NetObjectId id = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    auto pin = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(pin);
    REQUIRE(rig.Server(id).SetCharge(2));
    rig.server.replication.StopReplication(id, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    CHECK(rig.Traced(""));
    pin.Value().Reset();
    const ObjectHandle old = rig.ClientHandle(1);
    const NetObjectId next = rig.Add();
    REQUIRE((next.Index() == id.Index() && rig.Server(next).SetPower(3)));
    ReadBroken(rig);
    CHECK(rig.Traced("Heard.charge:1 On.charge:1 detach:1 "));
    CHECK(rig.FindClient(old)->charge == 2);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("")); // 새 객체는 만들지 않았다
    CHECK((rig.client.host.detached == 1 && rig.client.host.destroyed == 0));
    CHECK(
        (rig.client.replication.ObjectCount() == 0 && rig.client.replication.Store().Count() == 0));
}

} // namespace net_apply_failure_tests_file
} // namespace rocks::net::test
