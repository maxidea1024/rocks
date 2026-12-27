#include "NetApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <Object/NetApplyContext.h>

// 받은 값에서 무엇이 바뀌었다고 알리는지, 쓰다가 막히거나 더 기다릴 수 없을 때 통지가 빠지거나
// 겹치지 않는지의 시험이다(Docs/Design/GameNetworking 6.19·6.20절).
namespace rocks::net::test {
namespace net_apply_notice_tests_file {

using namespace reflection_fixture;

// 원소의 자리들을 세 자리 십진수의 합이 아니라 그대로 견준다.
bool Same(Span<const uint32> left, Span<const uint32> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TEST(NetApply_ListsTellWhichElementsChanged) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    rig.SetItems(id, Span<const int32>({10, 20, 30, 40}));
    uint32 calls = 0;
    // 처음 값은 모두 더한 것이다.
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("On.items", 1)) {
            ++calls;
            const auto& changes = *event.call->items;
            const uint32 all[] = {0, 1, 2, 3};
            CHECK((changes.previous.IsEmpty() && !changes.wholeChanged));
            CHECK((Same(changes.added, all) && changes.changed.IsEmpty()));
            CHECK(changes.removed.IsEmpty());
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 *On.items:1 "));

    // 둘째를 빼고 셋째를 고치고 끝에 더한다. 구독자는 문맥에서 같은 것을 본다.
    REQUIRE(rig.Server(id).items.TryRemoveAt(1));
    REQUIRE(rig.Server(id).items.TrySet(1, 31));
    REQUIRE(rig.Server(id).items.TryPushBack(50));
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        const uint32 added[] = {3};
        const uint32 changed[] = {1};
        const uint32 removed[] = {1};
        if (event.Is("On.items", 1)) {
            ++calls;
            const auto& changes = *event.call->items;
            CHECK((changes.previous.Size() == 4 && changes.previous[1] == 20));
            CHECK((Same(changes.added, added) && Same(changes.changed, changed)));
            CHECK((Same(changes.removed, removed) && !changes.wholeChanged));
            CHECK((event.self->items[1] == 31 && event.self->items[3] == 50));
        } else if (event.Is("Heard.items", 1)) {
            ++calls;
            const NetElementIndices& changes = *NetApplyContext::Current().elements;
            CHECK((Same(changes.added, added) && Same(changes.changed, changed)));
            CHECK((Same(changes.removed, removed) && !changes.wholeChanged));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.items:1 On.items:1 "));
    CHECK(calls == 3);
}

TEST(NetApply_MapsTellWhichElementsChanged) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    for (const int32 key : {1, 2, 3}) {
        REQUIRE(rig.Server(id).counts.InsertOrAssign(key, key * 10));
        REQUIRE(rig.Server(id).ranks.Add(key));
    }

    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 *On.counts:1 "));
    REQUIRE(rig.Server(id).counts.Erase(1));
    REQUIRE(rig.Server(id).counts.InsertOrAssign(2, 21));
    REQUIRE(rig.Server(id).counts.InsertOrAssign(7, 70));
    REQUIRE(rig.Server(id).ranks.Erase(3));
    uint32 calls = 0;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("On.counts", 1)) {
            ++calls;
            const auto& changes = *event.call->counts;
            const NetMap<int32, int32>& now = event.self->counts;
            CHECK((changes.added.Size() == 1 && changes.changed.Size() == 1 &&
                   changes.removed.Size() == 1 && !changes.wholeChanged));
            CHECK((*now.KeyAt(changes.added[0]) == 7 && *now.ValueAt(changes.added[0]) == 70));
            CHECK((*now.KeyAt(changes.changed[0]) == 2 && *now.ValueAt(changes.changed[0]) == 21));
            CHECK((*changes.previous.KeyAt(changes.removed[0]) == 1 &&
                   *changes.previous.ValueAt(changes.removed[0]) == 10));
        } else if (event.Is("Heard.ranks", 1)) {
            // 함수가 없어도 구독자가 있으면 이전 값과 자리를 준다.
            ++calls;
            const NetApplyContext& context = NetApplyContext::Current();
            REQUIRE((context.previous != nullptr && context.elements != nullptr));
            const auto& previous = *static_cast<const NetSet<int32>*>(context.previous);
            CHECK((previous.Count() == 3 && context.elements->removed.Size() == 1));
            CHECK(*previous.KeyAt(context.elements->removed[0]) == 3);
            CHECK((context.elements->added.IsEmpty() && context.elements->changed.IsEmpty()));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("On.counts:1 Heard.ranks:1 "));
    CHECK(calls == 2);
}

// 앞의 구독자가 컨테이너를 고쳤으면 뒤의 함수는 그때의 자리를 받는다.
TEST(NetApply_ElementsAreFoundAgainForEachListener) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    rig.SetItems(id, Span<const int32>({1, 2}));
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    REQUIRE(rig.Server(id).items.TryPushBack(3));
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("Heard.items", 1)) {
            CHECK(NetApplyContext::Current().elements->added.Size() == 1);
            REQUIRE(event.self->items.TryRemoveAt(0));
        } else if (event.Is("On.items", 1)) {
            const uint32 added[] = {1};
            const uint32 removed[] = {0};
            CHECK((Same(event.call->items->added, added) &&
                   Same(event.call->items->removed, removed)));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.items:1 On.items:1 "));
}

// 값을 쓰는 동안 돈 소멸자가 객체를 고치면 그 통지를 막고 알린다.
TEST(NetApply_WritesInsideElementCodeAreReported) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    rig.SetSparks(id, Span<const int32>({1}));
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    LogCounter logs(types.allocator);
    struct Dying {
        ApplyRig& rig;
        uint32 calls = 0;
    };
    for (uint32 round = 1; round <= 2; ++round) {
        Dying dying{rig};
        ApplyRig::Listener& copy = *rig.Client(1);
        REQUIRE(copy.sparks.Size() == 1);
        copy.sparks[0].user = &dying;
        copy.sparks[0].onDestroy = [](void* user) noexcept {
            auto& state = *static_cast<Dying*>(user);
            if (++state.calls == 1) {
                REQUIRE(state.rig.Client(1)->SetCharge(state.rig.Client(1)->charge + 1));
            }
        };
        rig.SetSparks(id, Span<const int32>({static_cast<int32>(10 + round)}));
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(dying.calls > 0);
        CHECK(rig.Client(1)->charge == static_cast<int32>(round));
        CHECK(rig.client.stats.Total(StatReplSuppressedNotifications) == round);
        CHECK(logs.errors == 1); // 필드마다 한 번이다
        CHECK(rig.Traced(""));
    }
}

// 쓰는 도중에 할당을 여러 번 하는 수다.
constexpr int32 LinkCount = 40;

// 한 번에 모두 바꾸는 frame이다.
struct Change {
    explicit Change(ApplyRig& rig_) noexcept : rig(rig_) {
        id = rig.Add();
        target = rig.server.Make<ReplicatedWriter>();
        auto registered =
            rig.server.replication.Register({.root = target.Handle()}, rig.server.context);
        CHECK(registered);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
        rig.trace.Clear();
    }

    void Make() noexcept {
        ApplyRig::Listener& object = rig.Server(id);
        CHECK(object.SetPower(5));
        CHECK(object.SetCharge(6));
        rig.SetItems(id, Span<const int32>({1, 2, 3}));
        CHECK(object.counts.InsertOrAssign(4, 40));
        CHECK(object.ranks.Add(9));
        object.hit.damage = 7;
        CHECK(object.hit.bones.TryPushBack(uint8{3}));
        rig.server.Mark(rig.ServerHandle(id), "hit");
        rig.SetPair(id, 0, target.Handle());
        rig.SetPair(id, 1, target.Handle());
        for (int32 key = 0; key < LinkCount; ++key) {
            rig.AddLink(id, key, target.Handle());
        }

        object.leader = WeakObjectRef<Object>(target.Handle());
        rig.server.Mark(rig.ServerHandle(id), "leader");
        added = rig.Add();
        CHECK(rig.Server(added).SetPower(8));
        rig.SetItems(added, Span<const int32>({5}));
        CHECK(rig.server.replication.SetOwner(id, rig.connection));
    }

    ApplyRig& rig;
    NetObjectId id{};
    NetObjectId added{};
    RootRef<ReplicatedWriter> target;
};

constexpr StringView OldNotices[] = {
    "Apply.power:1", "Heard.power:1", "On.power:1",    "Heard.charge:1", "On.charge:1",
    "Heard.items:1", "On.items:1",    "On.counts:1",   "Heard.ranks:1",  "On.hit:1",
    "On.pair:1",     "On.leader:1",   "Heard.links:1", "On.links:1"};
constexpr StringView NewNotices[] = {"spawn:3", "finish:3", "*On.power:3", "*On.items:3"};

bool HasEachOnce(const ApplyRig& rig) noexcept {
    bool once = true;
    for (const StringView notice : OldNotices) {
        once = once && rig.Count(notice) == 1;
    }

    for (const StringView notice : NewNotices) {
        once = once && rig.Count(notice) == 1;
    }

    return once && rig.Count("role:1") == 1 && rig.Count("told:1") == 1;
}

// 메모리가 어디서 모자라도, 쓴 값은 한 번 알리고 쓰지 않은 값은 알리지 않는다. 복제의 메모리와
// 객체의 메모리, 한 번의 실패와 이어지는 실패를 모두 본다.
TEST(NetApply_ShortMemoryNeitherLosesNorRepeatsNotices) {
    SystemAllocator system;
    for (const bool objects : {false, true}) {
        for (const bool lasting : {false, true}) {
            uint32 failures = 0;
            uint32 partial = 0;
            bool reached = true;
            for (uint32 attempt = 1; reached; ++attempt) {
                ReplicationTypes types;
                ShortAllocator failing(system);
                ScopedNetAllocatorOverride scope(failing);
                ShortAllocator own(system);
                ShortAllocator& shortage = objects ? own : failing;
                ApplyRig rig(types, objects ? &own : nullptr);
                rig.shortage = &shortage;
                Change change(rig);
                change.Make();
                TestPacket packet;
                rig.Write(packet);
                // 처음 값에서 바뀐 것으로만 부르고, 이전 값은 언제나 처음 것이다.
                rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
                    if (event.self == nullptr) {
                        return;
                    }

                    CHECK((event.call == nullptr || event.call->previous == 0));
                    const ApplyRig::Listener& self = *event.self;
                    CHECK((event.name != "On.pair" ||
                           (!self.pair[0].Handle().IsNull() && !self.pair[1].Handle().IsNull())));
                    CHECK((event.name != "On.links" || self.links.Count() == LinkCount));
                    CHECK((!event.Is("On.power", 1) || self.power == 5));
                    CHECK((event.name != "On.hit" ||
                           (self.hit.damage == 7 && self.hit.bones.Size() == 1)));
                });
                shortage.Fail(attempt, lasting);
                const ErrorCode error = rig.Read(packet);
                reached = shortage.Attempts() >= attempt;
                // 반쯤 쓴 필드가 있는 채로 끝난 때다.
                const usize links = rig.Client(1)->links.Count();
                partial += links != 0 && links != LinkCount ? 1 : 0;
                (void)rig.client.replication.ApplyPending(rig.client.context, 0);
                shortage.Stop();
                CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
                failures += reached ? 1 : 0;
                CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
                rig.Settle();
                CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
                const bool once = HasEachOnce(rig);
                CHECK(once);
                if (!once) {
                    (void)rig.Traced("every notice once");
                    return;
                }

                rig.client.replication.Clear(rig.client.context);
            }

            CHECK(failures > (objects ? 5u : 20u));
            CHECK((!objects || partial > 1));
        }
    }
}

// 다 쓰기 전에 새 값이 오고 이쪽 코드가 고쳐도, 한 번만 알리고 이전 값은 처음 쓰기 전의 것이다.
TEST(NetApply_WaitingFieldsAreToldWhenTheyAreWhole) {
    ReplicationTypes types;
    ApplyRig rig(types);
    Change change(rig);
    REQUIRE(rig.Client(1)->SetCharge(3));
    rig.trace.Clear();
    auto pin = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(pin);
    REQUIRE(rig.Server(change.id).SetCharge(6));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 1);
    // 아직 아무것도 쓰지 않았다. 그사이 고친 값이 이전 값이 된다.
    REQUIRE(rig.Client(1)->SetCharge(4));
    REQUIRE(rig.Server(change.id).SetCharge(7));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("~Heard.charge:1 "));
    int32 previous = 0;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        previous = event.call != nullptr ? event.call->previous : previous;
    });
    pin.Value().Reset();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("Heard.charge:1 On.charge:1 "));
    CHECK((previous == 4 && rig.Client(1)->charge == 7));

    // 기다리는 동안 처음 값으로 돌아왔으면 알리지 않는다.
    auto again = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(again);
    REQUIRE(rig.Server(change.id).SetCharge(8));
    CHECK(rig.Exchange() == ErrorCode::None);
    REQUIRE(rig.Server(change.id).SetCharge(7));
    CHECK(rig.Exchange() == ErrorCode::None);
    again.Value().Reset();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced(""));

    // 기다리다 없어진 객체의 것은 버린다.
    auto last = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(last);
    REQUIRE(rig.Server(change.id).SetCharge(9));
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.server.replication.Unregister(change.id);
    CHECK(rig.Exchange() == ErrorCode::None);
    last.Value().Reset();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("destroy:1 "));
}

// 다 쓰지 못한 채 놓아야 할 때다. 쓴 만큼은 알리고, 시작하지 않은 객체를 남기지 않는다.
TEST(NetApply_UnfinishedObjectsAreFinishedBeforeTheyAreKept) {
    ReplicationTypes types;
    for (const bool started : {true, false}) {
        for (const bool rejected : {false, true}) { // 실패 상태에서 비운다
            ApplyRig rig(types);
            const NetObjectId id = rig.Add();
            if (started) {
                CHECK(rig.Exchange() == ErrorCode::None);
                rig.trace.Clear();
            }

            // 새 부분을 만들지 못한다.
            (void)rig.AddPart(id);
            REQUIRE(rig.Server(id).SetCharge(4));
            rig.client.host.subobjectError = ErrorCode::OutOfMemory;
            CHECK(rig.Exchange() == ErrorCode::None);
            CHECK(rig.Traced(started ? "Heard.charge:1 On.charge:1 " : "spawn:1 "));
            rig.server.replication.StopReplication(id, rig.server.context);
            for (uint32 round = 0; round < 3; ++round) {
                CHECK(rig.Exchange() == ErrorCode::None);
            }

            CHECK((rig.Traced("") && rig.client.host.detached == 0));
            LogCounter logs(types.allocator);
            if (rejected) {
                CHECK(!rig.client.replication.ReadMessage(Span<const uint8>(), rig.client.context));
            }

            rig.client.replication.Clear(rig.client.context);
            if (started) {
                CHECK(rig.Traced("detach:1 "));
            } else {
                CHECK(rig.Traced(rejected ? "destroy:1 " : "finish:1 *On.charge:1 detach:1 "));
            }

            const bool kept = started || !rejected;
            CHECK(rig.client.host.detached == (kept ? 1 : 0));
            // 남기지 못한 것도 알린다.
            CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
            CHECK(logs.errors == 1);
            CHECK((rig.client.replication.ObjectCount() == 0 &&
                   rig.client.replication.Store().Count() == 0));
        }
    }
}

// 억지로 놓을 객체가 여럿이면 모두 끝낸 뒤에 알리고, 모두 알린 뒤에 놓는다.
TEST(NetApply_ObjectsForcedOutTogetherSeeEachOther) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId first = rig.Add();
    const NetObjectId second = rig.Add();
    (void)rig.AddPart(first);
    (void)rig.AddPart(second);
    REQUIRE(rig.Server(first).SetPower(1));
    REQUIRE(rig.Server(second).SetPower(2));
    rig.client.host.subobjectError = ErrorCode::OutOfMemory;
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.server.replication.StopReplication(first, rig.server.context);
    rig.server.replication.StopReplication(second, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    CHECK(rig.Traced("spawn:1 spawn:2 "));
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("finish", 2)) {
            REQUIRE(rig.Client(1)->SetPower(9)); // 앞 객체의 첫 값을 덮는다
        }
    });
    LogCounter logs(types.allocator);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("finish:1 finish:2 ~Apply.power:1 ~Heard.power:1 *Apply.power:1 "
                     "*Heard.power:1 *On.power:1 *On.power:2 detach:1 detach:2 "));
    CHECK((logs.errors == 2 && rig.client.host.detached == 2));
}

// 억지로 끝낼 때 시작하지 못하면 남기지 않는다. host가 이미 없앴다.
TEST(NetApply_ForcedObjectsMayFailToStart) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    (void)rig.AddPart(id);
    REQUIRE(rig.Server(id).SetPower(1));
    rig.client.host.subobjectError = ErrorCode::OutOfMemory;
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.server.replication.StopReplication(id, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    rig.client.host.finishError = ErrorCode::InvalidArgument;
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("spawn:1 finish:1 "));
    CHECK((rig.client.host.detached == 0 && rig.client.host.destroyed == 0));
    CHECK(rig.client.stats.Total(StatReplFinishFailed) == 1);
    CHECK(
        (rig.client.replication.ObjectCount() == 0 && rig.client.replication.Store().Count() == 0));
}

// 고정한 객체를 비우며 놓는다. 쓰기를 시작하지 못한 값은 알리지 않고 옛 값이 남는다.
TEST(NetApply_PinnedObjectsKeepTheirOldValues) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetCharge(1));
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    auto pin = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(pin);
    REQUIRE(rig.Server(id).SetCharge(2));
    rig.server.replication.StopReplication(id, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    LogCounter logs(types.allocator);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("detach:1 "));
    CHECK((rig.Client(1)->charge == 1 && logs.errors == 1));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
}

// 틀린 frame은 앞의 레코드도 객체에 쓰지 않는다. 비우면 다시 받는다.
TEST(NetApply_RejectedFramesDoNotReachObjects) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    REQUIRE(rig.Server(id).SetPower(5));
    const NetObjectId added = rig.Add();
    REQUIRE(rig.Server(added).SetPower(6));
    rig.server.Pass();
    // State frame의 내용만 꺼내 뒤에 틀린 것을 붙인다.
    uint8 body[NetMaxBodyBytes]{};
    NetPacketWriter packet(Span<uint8>(body), TestLedgerItems);
    CHECK(!rig.server.replication.WriteState(rig.connection, packet, rig.server.context));
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    REQUIRE(frames.Next(frame));
    uint8 wrong[NetMaxBodyBytes + 1]{};
    for (usize index = 0; index < frame.content.Size(); ++index) {
        wrong[index] = frame.content[index];
    }

    wrong[frame.content.Size()] = 0xFF;
    wrong[frame.content.Size() + 1] = 0xFF;
    NetBitReader reader(Span<const uint8>(wrong, frame.content.Size() + 2));
    CHECK(!rig.client.replication.ReadState(reader, rig.client.context));
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((rig.Traced("") && rig.Client(1)->power == 0));
    NetBitReader right(frame.content);
    CHECK(!rig.client.replication.ReadState(right, rig.client.context));
    CHECK(rig.Traced(""));
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.Traced("destroy:1 ")); // 만들지 않은 객체는 없앨 것도 없다
    CHECK(rig.client.replication.ObjectCount() == 0);
}

} // namespace net_apply_notice_tests_file
} // namespace rocks::net::test
