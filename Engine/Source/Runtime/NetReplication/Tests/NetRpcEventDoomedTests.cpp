#include "NetRpcEventTestSupport.h"

#include "../Private/NetStateWire.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <TestSupport/NFailAllocator.h>

// 파괴를 들었지만 마지막 RPC가 아직 돌지 않은 객체다(Docs/Design/GameNetworking 8.15절, NWD135).
// 없앨 때까지는 있는 객체다. 서버가 그 묶음을 만드는 쪽도 본다.
namespace rocks::net::test {
namespace net_rpc_event_doomed_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

// RPC를 받는 부분이 달린 객체다. 자기 필드가 그 부분을 가리킨다.
struct Speaker {
    explicit Speaker(RpcEventBed& bed) noexcept
        : root(bed.server.Make<ReplicatedListener>()), voice(bed.server.Make<RpcEvents>()) {
        bed.server.Get(root).leader = WeakObjectRef<Object>(voice.Handle());
        id = bed.Register(root.Handle(), {});
        CHECK(bed.server.replication.AddSubobject(id, voice.Handle(), bed.server.context));
    }

    ReplicatedListener* Here(RpcEventBed& bed) const noexcept {
        return bed.Client().Get<ReplicatedListener>(id);
    }

    RpcEvents* VoiceHere(RpcEventBed& bed) const noexcept {
        const usize count = bed.Client().replication.PartCount(id);
        return count > 1 ? bed.Client().Get<RpcEvents>(id, count - 1) : nullptr;
    }

    RootRef<ReplicatedListener> root;
    RootRef<RpcEvents> voice;
    NetObjectId id{};
};

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

// 레코드에 들어가는 가장 큰 인자를 부른다. 그 byte 수다.
int32 LoadLargest(RpcEventBed& bed, Allocator& allocator,
                  const RpcEventBed::Object& object) noexcept {
    int32 size = 1'100;
    do {
        --size;
        bed.Server(object).SendLoad(BytesOf(allocator, static_cast<usize>(size)));
    } while (bed.last.drop != NetRpcDrop::None && size > 900);
    CHECK(bed.last.drop == NetRpcDrop::None);
    return size;
}

// 마지막 본문이 자기 부분을 본다. 남도 그때까지 가리키다가, 없앤 그 자리에서 null과 통지를 받는다.
TEST(NetRpcDoomed_IsStillThereUntilTheEnd) {
    ReplicationTypes types;
    for (const bool started : {true, false}) {
        RpcEventBed bed(types);
        const Speaker speaker(bed);
        const auto watcher = bed.server.Make<ReplicatedListener>();
        bed.server.Get(watcher).leader = WeakObjectRef<Object>(speaker.voice.Handle());
        const NetObjectId watcherId = bed.Register(watcher.Handle(), {});
        (void)bed.Sync();
        ReplicatedListener* here = speaker.Here(bed);
        ReplicatedListener* there = bed.Client().Get<ReplicatedListener>(watcherId);
        RpcEvents* voice = speaker.VoiceHere(bed);
        REQUIRE((here != nullptr && there != nullptr && voice != nullptr));
        const ObjectHandle self = voice->Handle();
        REQUIRE((here->leader.Handle() == self && there->leader.Handle() == self));

        struct Seen {
            ReplicatedListener* here;
            ReplicatedListener* there;
            ObjectHandle self;
            uint32 calls = 0;
            uint32 ownNotices = 0;
            uint32 notices = 0;
        } seen{.here = here, .there = there, .self = self};
        voice->hook = [](RpcEvents&, int32, void* user) noexcept {
            auto& state = *static_cast<Seen*>(user);
            ++state.calls;
            CHECK(state.here->leader.Handle() == state.self);
            CHECK(state.there->leader.Handle() == state.self);
        };
        voice->hookUser = &seen;
        const auto notice = [](void* user, ReplicatedListener& listener,
                               const ReplicatedCall& call) noexcept {
            auto& state = *static_cast<Seen*>(user);
            if (call.name == "On.leader") {
                ++(&listener == state.here ? state.ownNotices : state.notices);
                CHECK((state.calls == 2 && listener.leader.Handle().IsNull()));
            }
        };
        here->onCall = notice;
        here->user = &seen;
        there->onCall = notice;
        there->user = &seen;

        bed.Client().host.playing = started;
        bed.server.Get(speaker.voice).SendTell(1);
        bed.server.Get(speaker.voice).SendTell(2);
        bed.server.replication.Unregister(speaker.id);
        // 서버의 필드도 곧 null로 온다. 그것을 담기 전의 패킷이 먼저 도착한다.
        TestPacket packet;
        bed.Write(packet);
        CHECK(bed.Read(packet) == ErrorCode::None);
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        if (started) {
            bed.Started();
        }

        bed.Resolve(packet, true);
        if (!started) {
            CHECK((seen.calls == 0 && bed.Client().host.destroyed == 0));
            CHECK((!bed.Client().replication.Find(speaker.id).IsNull() && seen.notices == 0));
            CHECK((here->leader.Handle() == self && there->leader.Handle() == self));
            // 보내는 쪽에서는 이미 없는 객체다.
            CHECK(bed.Client().replication.FindLive(self).IsNull());
            CHECK(!bed.Client().replication.StreamOf(speaker.id));
            (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
            CHECK((bed.Client().host.destroyed == 0 && seen.notices == 0));
            bed.Client().host.playing = true;
            bed.Started();
        }

        CHECK((seen.calls == 2 && bed.Client().host.destroyed == 1));
        CHECK((there->leader.Handle().IsNull() && seen.notices == 1 && seen.ownNotices == 0));
        CHECK(bed.Client().replication.Find(speaker.id).IsNull());
        CHECK(bed.Client().replication.ApplyPending(bed.Client().context, bed.now) == 0);
        CHECK(seen.notices == 1);
        there->onCall = nullptr;
    }
}

// 기다리던 것이 함께 끝난다. 남은 RPC가 없는 쪽이 먼저 없어진다.
TEST(NetRpcDoomed_OthersThatEndFirstAreGone) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto quiet = bed.Add();
    const auto first = bed.Add();
    const auto second = bed.Add();
    RpcEvents* here = bed.On(first);
    RpcEvents* other = bed.On(second);
    REQUIRE((here != nullptr && other != nullptr));
    struct Seen {
        ObjectHandle first;
        ObjectHandle second;
        uint32 calls = 0;
    } seen;
    const ObjectHandle otherSelf = other->Handle();
    here->hook = [](RpcEvents& self, int32, void* user) noexcept {
        auto& state = *static_cast<Seen*>(user);
        (state.calls++ == 0 ? state.first : state.second) = self.target;
    };
    here->hookUser = &seen;
    const SoftObjectRef<> none(NetAllocator());
    bed.Client().host.playing = false;
    bed.Server(first).SendShow(WeakObjectRef<Object>(quiet.root.Handle()), Name(), {}, none);
    bed.Server(first).SendShow(WeakObjectRef<Object>(second.root.Handle()), Name(), {}, none);
    bed.Server(second).SendTell(1);
    for (const NetObjectId id : {quiet.id, first.id, second.id}) {
        bed.server.replication.Unregister(id);
    }

    (void)bed.Sync(FullPacket);
    CHECK(bed.Client().host.destroyed == 1);
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((seen.calls == 2 && seen.first.IsNull() && seen.second == otherSelf));
    CHECK(bed.Client().host.destroyed == 3);
}

// 받은 자리로 옮길 수 있는지를 시험이 정한다. below는 above에 붙었다. above는 이미 없는 것에
// 붙었거나, hasRoot면 기다릴 것이 없다.
class Orphans final : public PlacementAnswers {
public:
    NetPlacementAnswer PlacementOf(NetObjectId id) noexcept override {
        if (id == above && !hasRoot) {
            return {.state = NetPlacementState::Missing};
        }

        if (id == below && first.IsNull()) {
            return {.state = NetPlacementState::Missing, .blocker = above};
        }

        return {};
    }

    bool Place(NetObjectId) noexcept override {
        return true;
    }

    bool Hold(NetObjectId) noexcept override {
        return false;
    }

    bool UseFinalPlace(NetObjectId) noexcept override {
        return false;
    }

    static void OnCall(void* user, HostCall call, NetObjectId id) noexcept {
        auto& self = *static_cast<Orphans*>(user);
        if (call == HostCall::Finish && self.first.IsNull()) {
            self.first = id;
        }
    }

    NetObjectId first{}; // 먼저 끝낸 것이다
    NetObjectId above{};
    NetObjectId below{};
    bool hasRoot = false;
};

struct PlacedEvents {
    RootRef<RpcEvents> root;
    RootRef<ReplicatedPlace> place;
    NetObjectId id{};
};

// 배치를 나르는 부분이 달린 객체다.
PlacedEvents AddPlaced(RpcEventBed& bed) noexcept {
    PlacedEvents made{.root = bed.server.Make<RpcEvents>(),
                      .place = bed.server.Make<ReplicatedPlace>()};
    const NetBasePart parts[] = {{.object = made.place.Handle()}};
    auto known = bed.server.replication.Register(
        {.root = made.root.Handle(), .subobjects = Span<const NetBasePart>(parts)},
        bed.server.context);
    CHECK(known);
    made.id = known ? known.Value() : NetObjectId{};
    return made;
}

// 새 객체가 붙을 부모와 함께 없어진다. 자리를 모르는 채 시작하고, 부른 것이 돈다.
TEST(NetRpcDoomed_NewObjectsDoNotWaitForGoneParents) {
    ReplicationTypes types;
    for (const bool belowFirst : {false, true}) {
        for (const bool playing : {true, false}) {
            Orphans orphans;
            RpcEventBed bed(types, {.client = {.placementType = TypeIdOf<ReplicatedPlace>()}});
            bed.Client().host.onCall = &Orphans::OnCall;
            bed.Client().host.onCallUser = &orphans;
            bed.Client().host.placement = &orphans;
            bed.Client().host.firstPart = TypeIdOf<ReplicatedPlace>();
            bed.Client().host.playing = playing;
            const PlacedEvents objects[] = {AddPlaced(bed), AddPlaced(bed)};
            orphans.above = objects[belowFirst ? 1 : 0].id;
            orphans.below = objects[belowFirst ? 0 : 1].id;
            (void)bed.Sync(FullPacket);
            // 아직 파괴를 듣지 않았으면 부모를 기다린다.
            CHECK((bed.Client().host.spawned == 2 && bed.Client().host.finished == 0));
            for (const PlacedEvents& object : objects) {
                bed.server.Get(object.root).SendTell(1);
                bed.server.replication.Unregister(object.id);
            }

            // 부모가 뒤의 패킷에 있을 수 있으므로 패킷만 읽고는 시작하지 않는다.
            (void)bed.Sync(FullPacket);
            CHECK(bed.Client().host.finished == 0);
            (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
            CHECK(bed.Client().host.finished == 2);
            CHECK(orphans.first == orphans.above);
            if (!playing) {
                CHECK(bed.Client().host.destroyed == 0);
                bed.Client().host.playing = true;
                bed.Started();
            }

            CHECK((bed.Got(StatRpcExecuted) == 2 && bed.Client().host.destroyed == 2));
            CHECK(bed.Client().replication.ObjectCount() == 0);
        }
    }
}

// 자식의 만들기와 파괴가 부모의 만들기보다 먼저 닿는다. 곧 올 부모를 없는 것으로 치지 않는다.
TEST(NetRpcDoomed_NewObjectsWaitForLateParents) {
    enum class Parent : uint8 {
        SameFrame,      // 이번 수신 단계 안에 온다
        BeforeTheWorld, // 몇 단계 뒤에 오지만 World가 아직 시작하지 않았다
        Never,          // 이 단계까지 오지 않았다
        NumberReused    // 단계가 끝나기 전에 자식의 번호가 다시 쓰인다
    };
    ReplicationTypes types;
    for (const Parent parent :
         {Parent::SameFrame, Parent::BeforeTheWorld, Parent::Never, Parent::NumberReused}) {
        Orphans orphans;
        orphans.hasRoot = true;
        RpcEventBed bed(types, {.server = {.maxObjects = 3},
                                .client = {.placementType = TypeIdOf<ReplicatedPlace>()}});
        RegistryHost& host = bed.Client().host;
        host.onCall = &Orphans::OnCall;
        host.onCallUser = &orphans;
        host.placement = &orphans;
        host.firstPart = TypeIdOf<ReplicatedPlace>();
        host.playing = host.started = parent != Parent::BeforeTheWorld;
        const auto apply = [&]() noexcept {
            (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        };

        const PlacedEvents above = AddPlaced(bed);
        orphans.above = above.id;
        bed.Pass();
        TestPacket lost;
        bed.Write(lost);
        const PlacedEvents below = AddPlaced(bed);
        orphans.below = below.id;
        bed.server.Get(below.root).SendTell(1);
        bed.Pass();
        TestPacket created;
        bed.Write(created);
        bed.server.replication.Unregister(below.id);
        bed.Pass();
        TestPacket ended;
        bed.Write(ended);
        for (const TestPacket* packet : {&created, &ended}) {
            CHECK(bed.Read(*packet) == ErrorCode::None);
            bed.Resolve(*packet, true);
        }

        CHECK((host.spawned == 1 && host.finished == 0 && bed.Got(StatRpcExecuted) == 0));
        PlacedEvents next;
        if (parent == Parent::BeforeTheWorld) {
            apply();
            apply();
            CHECK((host.finished == 0 && host.destroyed == 0));
        } else if (parent == Parent::NumberReused) {
            next = AddPlaced(bed);
            REQUIRE(next.id.Index() == below.id.Index());
            bed.Pass();
            TestPacket packet;
            bed.Write(packet);
            CHECK(bed.Read(packet) == ErrorCode::None);
            bed.Resolve(packet, true);
        }

        const bool late = parent == Parent::SameFrame || parent == Parent::BeforeTheWorld;
        if (late) {
            bed.Resolve(lost, false);
            (void)bed.Sync();
        }

        apply();
        CHECK(orphans.first == (late ? above.id : below.id));
        if (parent == Parent::BeforeTheWorld) {
            CHECK((bed.Got(StatRpcExecuted) == 0 && host.destroyed == 0));
            host.playing = host.started = true;
        }

        bed.Started();
        CHECK((bed.Got(StatRpcExecuted) == 1 && host.destroyed == 1));
        CHECK(bed.Client().replication.Find(below.id).IsNull());
        CHECK(bed.Client().replication.Find(above.id).IsNull() == !late);
        CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 0);
        if (!late) {
            bed.Resolve(lost, false);
            (void)bed.Sync();
        }
    }
}

// 자식마다 부모를 정한다. 부모가 끝나야 자식을 옮길 수 있다.
class Families final : public PlacementAnswers {
public:
    struct Pair {
        NetObjectId child{};
        NetObjectId parent{};
    };

    NetPlacementAnswer PlacementOf(NetObjectId id) noexcept override {
        for (const Pair& pair : pairs) {
            if (id == pair.child && !id.IsNull() && OrderOf(pair.parent) == 0) {
                return {.state = NetPlacementState::Missing, .blocker = pair.parent};
            }
        }

        return {};
    }

    bool Place(NetObjectId) noexcept override {
        return true;
    }

    bool Hold(NetObjectId) noexcept override {
        return false;
    }

    bool UseFinalPlace(NetObjectId) noexcept override {
        return false;
    }

    static void OnCall(void* user, HostCall call, NetObjectId id) noexcept {
        auto& self = *static_cast<Families*>(user);
        if (call == HostCall::Finish) {
            CHECK(self.count < 16);
            self.done[self.count++ % 16] = id;
        }
    }

    // 몇 번째로 끝났는지다. 아직이면 0이다.
    uint32 OrderOf(NetObjectId id) const noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (done[at] == id) {
                return at + 1;
            }
        }

        return 0;
    }

    Pair pairs[3];
    NetObjectId done[16]{};
    uint32 count = 0;
};

// 번호 하나를 비우려고 시작하는 것은 그 객체와 그것이 기다리는 것뿐이다. 다른 것의 부모는 뒤의
// 패킷에 있을 수 있다.
TEST(NetRpcDoomed_FreeingANumberStartsOnlyItsOwn) {
    ReplicationTypes types;
    for (const bool chained : {false, true}) {
        Families families;
        RpcEventBed bed(types, {.server = {.maxObjects = 5},
                                .client = {.placementType = TypeIdOf<ReplicatedPlace>()}});
        RegistryHost& host = bed.Client().host;
        host.onCall = &Families::OnCall;
        host.onCallUser = &families;
        host.placement = &families;
        host.firstPart = TypeIdOf<ReplicatedPlace>();
        host.playing = host.started = true;

        // 첫 패킷은 늦는다. 부모들이 거기에 있다. chained면 하나의 부모는 자식과 함께 오고, 그
        // 부모가 오지 않을 것을 기다린다.
        PlacedEvents parents[2];
        parents[0] = AddPlaced(bed);
        if (!chained) {
            parents[1] = AddPlaced(bed);
        }

        bed.Pass();
        TestPacket lost;
        bed.Write(lost);
        if (chained) {
            parents[1] = AddPlaced(bed);
            families.pairs[2] = {.child = parents[1].id, .parent = NetObjectId(900, 1)};
        }

        const PlacedEvents children[] = {AddPlaced(bed), AddPlaced(bed)};
        for (uint32 at = 0; at < 2; ++at) {
            families.pairs[at] = {.child = children[at].id, .parent = parents[at].id};
            bed.server.Get(children[at].root).SendTell(1);
        }

        if (chained) {
            bed.server.Get(parents[1].root).SendTell(1);
        }

        bed.Pass();
        TestPacket created;
        bed.Write(created, 0, FullPacket);
        for (const PlacedEvents& child : children) {
            bed.server.replication.Unregister(child.id);
        }

        if (chained) {
            bed.server.replication.Unregister(parents[1].id);
        }

        bed.Pass();
        TestPacket ended;
        bed.Write(ended, 0, FullPacket);
        for (const TestPacket* packet : {&created, &ended}) {
            CHECK(bed.Read(*packet) == ErrorCode::None);
            bed.Resolve(*packet, true);
        }

        CHECK((families.count == 0 && host.spawned == (chained ? 3 : 2)));
        const PlacedEvents next = AddPlaced(bed);
        const auto takes = [&](const PlacedEvents& object) noexcept {
            return next.id.Index() == object.id.Index();
        };
        const uint32 freed = takes(children[1]) || (chained && takes(parents[1])) ? 1 : 0;
        REQUIRE((freed == 1 || takes(children[0])));
        const uint32 kept = 1 - freed;
        bed.Pass();
        TestPacket packet;
        bed.Write(packet);
        CHECK(bed.Read(packet) == ErrorCode::None);
        bed.Resolve(packet, true);
        CHECK(families.OrderOf(children[kept].id) == 0);
        CHECK(families.OrderOf(children[freed].id) != 0);
        CHECK(bed.Got(StatRpcExecuted) == (chained && freed == 1 ? 2 : 1));
        if (chained && freed == 1) {
            CHECK(families.OrderOf(parents[1].id) != 0);
            CHECK(families.OrderOf(parents[1].id) < families.OrderOf(children[1].id));
        }

        // 남은 것의 부모가 온다.
        bed.Resolve(lost, false);
        (void)bed.Sync(FullPacket);
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        bed.Started();
        CHECK(families.OrderOf(children[kept].id) != 0);
        if (!chained || kept == 0) {
            const uint32 parent = families.OrderOf(parents[kept].id);
            CHECK((parent != 0 && parent < families.OrderOf(children[kept].id)));
        }

        CHECK(bed.Got(StatRpcExecuted) == (chained ? 3 : 2));
        CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 0);
    }
}

// 시작 처리 뒤에 메모리가 없다. 버리지 않고 다음 시작 처리까지 둔다.
TEST(NetRpcDoomed_StaysWhileMemoryIsShort) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 waits = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 100; ++attempt) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        bed.Client().host.playing = false;
        bed.Server(object).SendTell(1);
        bed.Server(object).SendTell(2);
        bed.server.replication.Unregister(object.id);
        (void)bed.Sync();
        bed.Client().host.playing = true;
        failing.FailOnAttempt(attempt);
        bed.Started();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (bed.Client().host.destroyed == 0) {
            ++waits;
            CHECK(bed.Client().replication.WaitingRpcCount() != 0);
            bed.Started();
        }

        CHECK((bed.Got(StatRpcExecuted) == 2 && bed.Client().host.destroyed == 1));
        CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 0);
    }

    CHECK((finished && waits != 0));

    // 그사이 번호가 다시 쓰이면 까닭이 메모리다.
    RpcEventBed bed(types, {.server = {.maxObjects = 2}});
    const auto object = bed.Add();
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    bed.Client().host.playing = true;
    failing.FailFromAttempt(1);
    bed.Started();
    failing.DisableFailure();
    CHECK(bed.Client().host.destroyed == 0);
    // 이제 돌 수 있으므로 비우기 앞의 적용에서 돈다.
    const auto next = bed.Add();
    REQUIRE((next.id.Index() == object.id.Index() && bed.On(next) != nullptr));
    CHECK((bed.Got(StatRpcExecuted) == 1 && bed.Client().host.destroyed == 1));
}

// 없애기로 한 객체가 돌아온다. 그 만들기의 할당마다 실패해도 같은 객체로 이어진다.
TEST(NetRpcDoomed_ReturningSurvivesShortMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
        RpcEventBed bed(types);
        const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        const RpcEvents* mine = bed.On(object);
        bed.Client().host.playing = false;
        bed.Server(object).SendTell(1);
        (void)bed.Sync();
        CHECK(bed.server.replication.SetOwner(object.id, 0));
        (void)bed.Sync();
        CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
        bed.Pass();
        bed.Server(object).SendTell(2);
        TestPacket packet;
        bed.Write(packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode outcome = bed.Read(packet);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK((outcome == ErrorCode::None || outcome == ErrorCode::OutOfMemory));
        failures += outcome == ErrorCode::None ? 0 : 1;
        bed.Resolve(packet, outcome == ErrorCode::None);
        bed.Drain();
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
        CHECK((bed.On(object) == mine && bed.Client().host.destroyed == 0));
        bed.Client().host.playing = true;
        bed.Started();
        CHECK((bed.Heard(object, 1, 2) && bed.Client().host.destroyed == 0));
    }

    CHECK((finished && failures != 0));
}

// 마지막 본문이 자기나 남을 없애고 접속까지 끝낸다.
TEST(NetRpcDoomed_BodiesMayTearThingsDown) {
    ReplicationTypes types;
    for (const uint32 act : {0u, 1u, 2u}) {
        RpcEventBed bed(types);
        const auto first = bed.Add();
        const auto second = bed.Add();
        struct Context {
            RpcEventBed* bed;
            ObjectHandle victim;
            uint32 act;
            uint32 calls = 0;
        } context{.bed = &bed, .victim = {}, .act = act};
        context.victim = bed.Client().replication.Find(act == 0 ? first.id : second.id);
        const auto body = [](RpcEvents&, int32, void* user) noexcept {
            auto& state = *static_cast<Context*>(user);
            if (state.calls++ != 0) {
                return;
            }

            if (state.act == 2) {
                state.bed->Client().replication.EndRpcs(state.bed->Client().context,
                                                        NetRpcDrop::Disconnected);
            } else {
                state.bed->Client().host.Lose(state.victim);
            }
        };
        for (const auto* object : {&first, &second}) {
            bed.On(*object)->hook = body;
            bed.On(*object)->hookUser = &context;
        }

        bed.Client().host.playing = false;
        bed.Server(first).SendTell(1);
        bed.Server(second).SendTell(1);
        bed.server.replication.Unregister(first.id);
        bed.server.replication.Unregister(second.id);
        (void)bed.Sync();
        bed.Client().host.playing = true;
        bed.Started();
        CHECK(context.calls == (act == 0 ? 2 : 1));
        CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == (act == 1 ? 1 : 0));
        CHECK(bed.ReceiveDrops(NetRpcDrop::Disconnected) == (act == 2 ? 1 : 0));
        CHECK(bed.Client().replication.ObjectCount() == 0);
        bed.Client().replication.Clear(bed.Client().context);
    }
}

// 떼어 낸 객체의 부분에 온 것이 번호를 비운 뒤에도 남았다. 다 돌면 부분을 놓는다.
TEST(NetRpcDoomed_ReleasedPartsAreKeptForTheirCalls) {
    ReplicationTypes types;
    for (const bool clears : {false, true}) {
        RpcEventBed bed(types, {.server = {.maxObjects = 2}});
        const Speaker speaker(bed);
        (void)bed.Sync();
        RpcEvents* voice = speaker.VoiceHere(bed);
        REQUIRE(voice != nullptr);
        bed.Client().host.playing = false;
        bed.server.Get(speaker.voice).SendTell(1);
        (void)bed.Sync();
        bed.server.replication.StopReplication(speaker.id, bed.server.context);
        (void)bed.Sync();
        const auto next = bed.Add();
        REQUIRE(bed.On(next) != nullptr);
        CHECK((bed.Client().host.detached == 1 && bed.Client().host.detachedWithCalls == 1));
        CHECK(bed.Client().host.keptPartsDropped == 0);
        bed.Client().host.playing = true;
        if (clears) {
            bed.Client().replication.Clear(bed.Client().context);
        } else {
            bed.Started();
            CHECK((voice->log.Size() == 1 && voice->log[0] == 1));
        }

        CHECK(bed.Client().host.keptPartsDropped == 1);
    }
}

// --- 서버가 묶음을 만든다 ---

// 비워진 채 다시 보낼 순번 뒤의 것이 이미 도착해 앞을 기다린다. 빈 순번을 빼면 그것이 돌지 않는다.
TEST(NetRpcDoomed_SentEmptySequencesAreCarried) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    auto part = bed.server.Make<RpcEvents>();
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    (void)bed.Sync();
    struct Heard {
        uint32 calls = 0;
        int32 last = 0;
    } heard;
    bed.On(object)->hook = [](RpcEvents&, int32 value, void* user) noexcept {
        auto& state = *static_cast<Heard*>(user);
        ++state.calls;
        state.last = value;
    };
    bed.On(object)->hookUser = &heard;
    bed.server.Get(part).SendTell(7);
    bed.Pass();
    TestPacket lost;
    bed.Write(lost);
    bed.Server(object).SendTell(1);
    bed.Pass();
    TestPacket arrived;
    bed.Write(arrived);
    CHECK(bed.Read(arrived) == ErrorCode::None);
    bed.Resolve(lost, false);
    bed.Resolve(arrived, true);
    CHECK((heard.calls == 0 && bed.Client().replication.WaitingRpcCount() == 1));
    CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
    bed.Pass(); // 부분의 것이 빈 순번이 된다
    bed.server.replication.Unregister(object.id);
    (void)bed.Sync();
    CHECK((heard.calls == 1 && heard.last == 1 && bed.Client().host.destroyed == 1));
}

// 묶음의 크기에서 잘린 것 뒤에 이미 도착한 것이 있다. 함께 잃은 것으로 알린다.
TEST(NetRpcDoomed_CutCallsNameWhatWaitedForThem) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    TestPacket lost[2];
    for (TestPacket& packet : lost) {
        bed.Server(object).SendLoad(BytesOf(types.allocator, 900));
        bed.Pass();
        bed.Write(packet, 0, FullPacket);
    }

    bed.Server(object).SendTell(1);
    bed.Pass();
    TestPacket arrived;
    bed.Write(arrived);
    CHECK(bed.Read(arrived) == ErrorCode::None);
    bed.Resolve(lost[0], false);
    bed.Resolve(lost[1], false);
    bed.Resolve(arrived, true);
    const uint32 before = logs.warnings;
    bed.server.replication.Unregister(object.id);
    CHECK((logs.warnings == before + 1 && bed.SendDrops(NetRpcDrop::WithObject) == 1));
    CHECK(text.View().Contains("1 later ones were confirmed"));
    (void)bed.Sync(FullPacket);
    CHECK((bed.Got(StatRpcExecuted) == 1 && bed.Client().host.destroyed == 1));
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 1);
}

// 한꺼번에 많이 없어져도 경고는 1초에 하나다. 다음 것이 그사이의 수를 적는다.
TEST(NetRpcDoomed_CutWarningsAreLimited) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcEventBed bed(types);
    const auto lose = [&](const RpcEventBed::Object& object) noexcept {
        for (int32 value = 0; value < 40; ++value) {
            bed.Server(object).SendTell(value);
        }

        bed.server.replication.Unregister(object.id);
    };
    const RpcEventBed::Object objects[] = {bed.Add(), bed.Add(), bed.Add()};
    const uint32 before = logs.warnings;
    lose(objects[0]);
    lose(objects[1]);
    CHECK((logs.warnings == before + 1 && bed.SendDrops(NetRpcDrop::WithObject) == 16));
    // 뒤에 잃는 것이 없어도 그사이의 수를 말한다.
    bed.now += 1'000 * RpcEventBed::MsNs - 1;
    bed.Pass();
    CHECK(logs.warnings == before + 1);
    ++bed.now;
    bed.Pass();
    CHECK((logs.warnings == before + 2 && text.View().Contains("8 more reliable RPCs were lost")));
    lose(objects[2]);
    CHECK((logs.warnings == before + 2 && bed.SendDrops(NetRpcDrop::WithObject) == 24));
    const auto late = bed.Add();
    bed.now += 1'000 * RpcEventBed::MsNs;
    lose(late);
    CHECK((logs.warnings == before + 3 && text.View().Contains("8 others were lost this way")));
    bed.now += 1'000 * RpcEventBed::MsNs;
    bed.Pass();
    CHECK(logs.warnings == before + 3);
}

// 지금 패킷에 들어가지 않는 파괴가 다른 객체의 것을 막지 않는다. 다음 패킷에는 그것이 앞이다.
TEST(NetRpcDoomed_LargeEndsDoNotHoldOthers) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.settings = {.maxLargeBytes = 0}});
    const auto small = bed.Add();
    const auto large = bed.Add();
    const auto other = bed.Add();
    const int32 size = LoadLargest(bed, types.allocator, large);
    int32 heard = 0;
    bed.On(large)->hook = [](RpcEvents&, int32 value, void* user) noexcept {
        *static_cast<int32*>(user) = value;
    };
    bed.On(large)->hookUser = &heard;
    bed.server.replication.Unregister(small.id);
    bed.server.replication.Unregister(large.id);
    bed.Server(other).SendTell(5);
    bed.Pass();
    TestPacket first;
    bed.Write(first, 0, FullPacket - 40); // 큰 파괴는 빈 패킷에만 들어간다
    CHECK((first.more && bed.Read(first) == ErrorCode::None));
    CHECK((bed.Client().host.destroyed == 1 && bed.On(small) == nullptr));
    CHECK((bed.Heard(other, 5, 1) && heard == 0));
    TestPacket second;
    bed.Write(second, 0, FullPacket);
    CHECK(bed.Read(second) == ErrorCode::None);
    CHECK((bed.Client().host.destroyed == 2 && heard == size));
    bed.Resolve(first, true);
    bed.Resolve(second, true);
    CHECK(bed.Rpcs().PendingCalls(bed.Connection()) == 0);
}

// 받는 쪽도 함께 내리는 레벨의 객체다. 묶지 않고 조용히 버린다.
TEST(NetRpcDoomed_LevelMembersCarryNothing) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    for (int32 value = 0; value < 40; ++value) {
        bed.Server(object).SendTell(value);
    }

    const auto argument = bed.server.Make<RpcEvents>();
    bed.Expect(argument.Handle(), argument.Handle());
    const SoftObjectRef<> none(NetAllocator());
    bed.Server(object).SendShow(WeakObjectRef<Object>(argument.Handle()), Name(), {}, none);
    REQUIRE(bed.last.held);
    const uint32 before = logs.warnings;
    bed.server.replication.UnregisterWithLevel(object.id);
    CHECK((bed.Rpcs().HeldCalls() == 0 && bed.lastHeld.drop == NetRpcDrop::WithLevel));
    CHECK((bed.CallDrops(NetRpcDrop::WithLevel) == 1 && logs.warnings == before));
    CHECK(bed.SendDrops(NetRpcDrop::WithObject) == 40);
    (void)bed.Sync();
    CHECK((bed.Client().host.destroyed == 1 && bed.Got(StatRpcReceived) == 0));
    bed.server.replication.UnregisterWithLevel(object.id); // 옛 번호다
    bed.Forget(argument.Handle());
}

} // namespace net_rpc_event_doomed_tests_file
} // namespace rocks::net::test
