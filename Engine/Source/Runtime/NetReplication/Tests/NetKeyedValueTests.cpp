#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/NetContainers.h>
#include <Platform/FloatingPointEnvironment.h>
#include <TestSupport/NFailAllocator.h>

// 원소 단위 컨테이너의 상태와 delta 시험이다(Docs/Design/GameNetworking 6.16절).
namespace rocks::net::test {
namespace net_keyed_value_tests_file {

using rocks::test::NFailAllocator;

const FieldNetMeta LabelMeta{.maxCount = 8, .maxElementBytes = 12};
const FieldNetMeta CountMeta{.maxCount = 40};

const NetValueShape IntPart{.kind = ValueKind::Int32};
const NetValueShape StringPart{.kind = ValueKind::Utf8String};
const NetValueShape IntAndString[] = {IntPart, StringPart};
const NetValueShape StringAndInt[] = {StringPart, IntPart};

template <class T>
NetValueShape KeyedShape(ValueKind kind, Span<const NetValueShape> children,
                         const FieldNetMeta* net) noexcept {
    return {.id = {3, 0},
            .name = "items",
            .kind = kind,
            .net = net,
            .container = rocks::detail::ContainerOpsOf<T>(),
            .children = children};
}

Span<const NetValueShape> One(const NetValueShape& shape) noexcept {
    return Span<const NetValueShape>(&shape, 1);
}

// 필드 하나의 상태 하나다.
class StateCell {
public:
    explicit StateCell(const NetSchema& schema) noexcept : schema_(schema) {
        schema_.InitializeState(View());
    }

    ~StateCell() {
        schema_.ReleaseState(View());
    }

    StateCell(const StateCell&) = delete;
    StateCell& operator=(const StateCell&) = delete;

    Span<uint8> View() noexcept {
        return Span<uint8>(bytes_, sizeof(bytes_));
    }

private:
    const NetSchema& schema_;
    alignas(NetStateAlignment) uint8 bytes_[64] = {};
};

struct Sent {
    bool read = false;
    bool changed = false;
    bool delta = false;
    usize bits = 0;
};

// server가 since까지 받은 client에게 보낸다.
Sent SendSince(FieldRig& rig, StateCell& server, StateCell& client, uint32 since) noexcept {
    NetBitWriter writer(Span<uint8>(rig.wire, sizeof(rig.wire)));
    rig.schema->WriteSince(0, server.View(), since, writer, NetAudience::Observer, rig.context);
    CHECK(!writer.HasOverflowed());
    Sent sent{.bits = writer.BitPosition()};
    CHECK(sent.bits <= rig.schema->FieldNode(0).maxBits + rig.slackBits);
    NetBitReader peek(writer.View());
    sent.delta = peek.ReadBool();
    NetBitReader reader(writer.View());
    auto read = rig.schema->Read(0, reader, client.View(), NetAudience::Observer, rig.context);
    sent.read = read && reader.BitPosition() == sent.bits;
    sent.changed = read && read.Value();
    return sent;
}

bool Quantize(FieldRig& rig, const void* value, StateCell& state, uint32 revision) noexcept {
    rig.context.revision = revision;
    auto changed = rig.schema->Quantize(0, value, state.View(), rig.context);
    rig.context.revision = 0;
    CHECK(changed);
    return changed && changed.Value();
}

void Label(NetMap<int32, String>& map, Allocator& allocator, int32 key, StringView text) noexcept {
    String value(allocator);
    CHECK(value.TryAssign(text));
    CHECK(map.InsertOrAssign(key, Move(value)));
}

TEST(NetKeyedValue_ContainersRoundTrip) {
    SystemAllocator system;
    {
        using Map = NetMap<int32, String>;
        FieldRig rig(KeyedShape<Map>(ValueKind::Map, IntAndString, &LabelMeta));
        REQUIRE(rig.schema);
        CHECK(rig.schema->FieldNode(0).form == NetValueForm::KeyedMap);
        Map sent(system);
        Map received(system);
        CHECK(rig.Send(&sent, &received) && received.IsEmpty());
        Label(sent, system, 7, "seven");
        Label(sent, system, -2, "");
        CHECK(rig.Send(&sent, &received));
        CHECK(received.Count() == 2 && received.Find(7)->View() == "seven" &&
              received.Find(-2)->IsEmpty());
        sent.Clear();
        CHECK(rig.Send(&sent, &received) && received.IsEmpty());
    }

    {
        FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &CountMeta));
        REQUIRE(rig.schema);
        CHECK(rig.schema->FieldNode(0).form == NetValueForm::KeyedSet);
        NetSet<int32> sent(system);
        NetSet<int32> received(system);
        CHECK(sent.Add(3) && sent.Add(1));
        CHECK(rig.Send(&sent, &received));
        CHECK(received.Count() == 2 && received.Contains(1) && received.Contains(3));
    }

    {
        // 순서와 ID가 함께 간다.
        FieldRig rig(KeyedShape<NetList<int32>>(ValueKind::Array, One(IntPart), &CountMeta));
        REQUIRE(rig.schema);
        CHECK(rig.schema->FieldNode(0).form == NetValueForm::KeyedMap);
        NetList<int32> sent(system);
        NetList<int32> received(system);
        for (int32 value : {5, 9, 1}) {
            CHECK(sent.TryPushBack(value));
        }

        CHECK(sent.TryInsert(7, 1));
        CHECK(rig.Send(&sent, &received) && received.Size() == 4);
        for (usize index = 0; index < 4; ++index) {
            CHECK(received[index] == sent[index] && received.IdAt(index) == sent.IdAt(index));
        }
    }

    {
        // 순서가 달라도 원소와 ID는 같다.
        FieldRig rig(KeyedShape<NetArray<int32>>(ValueKind::Array, One(IntPart), &CountMeta));
        REQUIRE(rig.schema);
        NetArray<int32> sent(system);
        NetArray<int32> received(system);
        for (int32 value : {5, 9, 1, 4}) {
            CHECK(sent.TryPushBack(value));
        }

        CHECK(sent.TryRemoveAt(0));
        CHECK(rig.Send(&sent, &received) && received.Size() == 3);
        CHECK(received[0] == 9 && received[1] == 1 && received[2] == 4);
        CHECK(received.IdAt(0) == 2 && received.IdAt(2) == 4);
        CHECK(sent.TryModify(0, [](int32& value) noexcept { value = 40; }));
        CHECK(rig.Send(&sent, &received) && received[2] == 40);
    }
}

// 다른 라이브러리가 반올림을 바꿔 놓은 쪽도 원소를 그대로 받는다.
TEST(NetKeyedValue_IgnoresTheFloatingPointSettings) {
    SystemAllocator system;
    using Map = NetMap<int32, Vec3d>;
    const FieldNetMeta scale{.quantize = NetQuantizeMode::Scale, .maxCount = 8};
    const NetValueShape parts[] = {IntPart,
                                   {.kind = ValueKind::Struct, .math = NetMathType::Vec3d}};
    FieldRig rig(KeyedShape<Map>(ValueKind::Map, parts, &scale));
    REQUIRE(rig.schema);
    REQUIRE(rig.schema->FieldNode(0).form == NetValueForm::KeyedMap);
    StateCell server(*rig.schema);
    Map map(system);
    REQUIRE(map.InsertOrAssign(1, Vec3d(1.0e-39, 1.0e-39, 3.0e-39)));
    CHECK(Quantize(rig, &map, server, 1));
    REQUIRE(map.InsertOrAssign(2, Vec3d(2.0e-39, 5.0e-39, 1.0)));
    CHECK(Quantize(rig, &map, server, 2));
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    for (const uint64 change :
         {platform::detail::FlushToZeroBit(), platform::detail::RoundTowardZeroBits()}) {
        StateCell client(*rig.schema);
        platform::detail::WriteFloatingPointControl(usual | change);
        const Sent whole = SendSince(rig, server, client, 0);
        const Sent since = SendSince(rig, server, client, 1);
        platform::detail::WriteFloatingPointControl(usual);
        CHECK(whole.read && whole.changed);
        CHECK(since.read && since.delta && !since.changed);
        CHECK(rig.schema->IsSame(0, server.View(), client.View()));
    }
}

TEST(NetKeyedValue_DeltaCarriesOnlyChangedKeys) {
    SystemAllocator system;
    FieldRig rig(KeyedShape<NetMap<int32, String>>(ValueKind::Map, IntAndString, &LabelMeta));
    REQUIRE(rig.schema);
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    NetMap<int32, String> map(system);
    for (int32 key = 0; key < 6; ++key) {
        Label(map, system, key, "0123456789");
    }

    CHECK(Quantize(rig, &map, server, 3));
    const Sent full = SendSince(rig, server, client, 0);
    CHECK(full.read && full.changed && !full.delta);
    CHECK(!Quantize(rig, &map, server, 4)); // 같은 값은 순번을 올리지 않는다

    // 원소 하나: 개수(4 bit)·키(8)·길이(4)·글자, 지운 키 수(5)
    Label(map, system, 2, "two");
    CHECK(Quantize(rig, &map, server, 5));
    const Sent one = SendSince(rig, server, client, 3);
    CHECK(one.read && one.changed && one.delta);
    CHECK(one.bits == 1 + 4 + 8 + 4 + 3 * 8 + 5);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
    // 같은 delta를 다시 받아도 그대로다.
    const Sent again = SendSince(rig, server, client, 3);
    CHECK(again.read && !again.changed);

    // 지우기는 키만 간다. 다시 생기면 원소로 간다.
    CHECK(map.Erase(4));
    CHECK(Quantize(rig, &map, server, 6));
    const Sent removed = SendSince(rig, server, client, 5);
    CHECK(removed.read && removed.changed && removed.bits == 1 + 4 + 5 + 8);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
    Label(map, system, 4, "back");
    CHECK(map.Erase(1));
    CHECK(Quantize(rig, &map, server, 7));
    for (uint32 since : {3u, 5u, 6u}) {
        StateCell late(*rig.schema);
        CHECK(SendSince(rig, server, late, 0).read);
        const Sent delta = SendSince(rig, server, late, since);
        CHECK(delta.read && delta.delta && !delta.changed);
    }

    CHECK(SendSince(rig, server, client, 6).changed);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));

    // 바뀐 것이 전체만큼이면 전체를 보낸다.
    for (int32 key = 0; key < 6; ++key) {
        Label(map, system, key, "new");
    }

    CHECK(Quantize(rig, &map, server, 8));
    const Sent all = SendSince(rig, server, client, 7);
    CHECK(all.read && all.changed && !all.delta);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
}

TEST(NetKeyedValue_CookedContentHasNoHistory) {
    SystemAllocator system;
    FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &CountMeta));
    REQUIRE(rig.schema);
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    NetSet<int32> set(system);
    CHECK(set.Add(1) && set.Add(2) && set.Add(3) && set.Add(4));
    // 양쪽이 쿠킹된 값을 갖고 있다. 그 뒤의 변경만 순번을 받는다.
    CHECK(Quantize(rig, &set, server, 0) && Quantize(rig, &set, client, 0));
    CHECK(set.Erase(1) && set.Add(9));
    CHECK(Quantize(rig, &set, server, 12));
    const Sent delta = SendSince(rig, server, client, 11);
    CHECK(delta.read && delta.delta && delta.changed);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
}

// 지웠다는 레코드를 잃은 상대는 상한까지만 받고, 잃은 구간을 다시 받으면 같아진다.
TEST(NetKeyedValue_EntriesBeyondTheLimitWaitForTheLostRemovals) {
    SystemAllocator system;
    FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &CountMeta));
    REQUIRE(rig.schema);
    REQUIRE(TryRegisterNetReplicationStats());
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    rig.context.stats = &stats;
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    NetSet<int32> set(system);
    for (int32 key = 0; key < 40; ++key) {
        REQUIRE(set.Add(key));
    }

    CHECK(Quantize(rig, &set, server, 1));
    CHECK(SendSince(rig, server, client, 0).read);
    CHECK((set.Erase(3) && set.Erase(30)));
    CHECK(Quantize(rig, &set, server, 2)); // 이 구간을 잃는다
    CHECK((set.Add(-7) && set.Add(90)));
    CHECK(Quantize(rig, &set, server, 3));
    const Sent beyond = SendSince(rig, server, client, 2);
    CHECK((beyond.read && beyond.delta && !beyond.changed));
    CHECK(stats.Total(StatReplEntriesSkipped) == 2);
    CHECK(!rig.schema->IsSame(0, server.View(), client.View()));

    CHECK(SendSince(rig, server, client, 1).changed);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
    CHECK(stats.Total(StatReplEntriesSkipped) == 2);
}

// 임의의 연산을 하며 임의의 때에 받던 연결들이, 전체를 받은 것과 늘 같다.
TEST(NetKeyedValue_RandomDeltasMatchTheFullState) {
    SystemAllocator system;
    constexpr usize ClientCount = 6;
    for (uint64 seed = 1; seed <= 12; ++seed) {
        const FieldNetMeta tight{.maxCount = 40, .maxElementBytes = 6};
        FieldRig small(KeyedShape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, &tight));
        REQUIRE(small.schema);
        RandomStream random(seed);
        NetMap<String, int32> map(system);
        StateCell server(*small.schema);
        StateCell* clients[ClientCount];
        alignas(StateCell) uint8 storage[ClientCount][sizeof(StateCell)];
        uint32 seen[ClientCount] = {};
        for (usize index = 0; index < ClientCount; ++index) {
            clients[index] = ::new (storage[index]) StateCell(*small.schema);
        }

        uint32 deltas = 0;
        uint32 fulls = 0;
        for (uint32 revision = 1; revision <= 400; ++revision) {
            const uint32 changes = random.NextUInt32() % 5;
            for (uint32 change = 0; change < changes; ++change) {
                const char text[] = {'k', static_cast<char>('a' + random.NextUInt32() % 6),
                                     static_cast<char>('a' + random.NextUInt32() % 6)};
                String key(system);
                CHECK(key.TryAssign(StringView(text, 2 + random.NextUInt32() % 2)));
                const uint32 kind = random.NextUInt32() % 40;
                if (kind == 0) {
                    map.Clear();
                } else if (kind < 16 || map.Count() >= 38) {
                    (void)map.Erase(key.View());
                } else {
                    CHECK(
                        map.InsertOrAssign(Move(key), static_cast<int32>(random.NextUInt32() % 3)));
                }
            }

            (void)Quantize(small, &map, server, revision);
            const usize index = random.NextUInt32() % ClientCount;
            // 잃은 것을 다시 보내듯 이미 받은 것보다 앞에서 시작하기도 한다.
            const uint32 back = random.NextUInt32() % 3 == 0 ? random.NextUInt32() % 4 : 0;
            const uint32 since = seen[index] > back ? seen[index] - back : 0;
            const Sent sent = SendSince(small, server, *clients[index], since);
            CHECK(sent.read);
            deltas += sent.delta ? 1 : 0;
            fulls += sent.delta ? 0 : 1;
            CHECK(small.schema->IsSame(0, server.View(), clients[index]->View()));
            seen[index] = revision;
        }

        CHECK(deltas > 100 && fulls > 5);
        for (StateCell* client : clients) {
            client->~StateCell();
        }
    }
}

TEST(NetKeyedValue_LostRemovalsDoNotOverflowTheLimit) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 4};
    FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &meta));
    REQUIRE(rig.schema);
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    StateCell before(*rig.schema);
    NetSet<int32> set(system);
    CHECK(set.Add(1) && set.Add(2) && set.Add(3) && set.Add(4));
    CHECK(Quantize(rig, &set, server, 1));
    CHECK(SendSince(rig, server, client, 0).read && SendSince(rig, server, before, 0).read);
    CHECK(set.Erase(1));
    CHECK(Quantize(rig, &set, server, 2)); // 이 레코드를 잃는다
    CHECK(set.Add(5));
    CHECK(Quantize(rig, &set, server, 3));
    // 받는 쪽은 넷이 차 있어 5를 받지 않는다. 위반이 아니다.
    const Sent next = SendSince(rig, server, client, 2);
    CHECK(next.read && next.delta && !next.changed);
    CHECK(rig.schema->IsSame(0, client.View(), before.View()));
    // 손실이 확정되면 1부터 다시 보낸다.
    const Sent again = SendSince(rig, server, client, 1);
    CHECK(again.read && again.delta && again.changed);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
}

// 7.10절의 확정·손실 규칙으로 보내며 레코드를 잃는다. 받는 쪽은 언제나 읽을 수 있고, 조용해지면
// 서버와 같다.
TEST(NetKeyedValue_LostRecordsConverge) {
    struct Record {
        uint32 from = 0;
        uint32 to = 0;
        bool lost = false;
    };
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 8};
    uint32 losses = 0;
    for (uint64 seed = 1; seed <= 20; ++seed) {
        FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &meta));
        REQUIRE(rig.schema);
        RandomStream random(seed);
        StateCell server(*rig.schema);
        StateCell client(*rig.schema);
        NetSet<int32> set(system);
        constexpr usize Delay = 4; // 결과를 아는 데 걸리는 패스 수
        Record flight[Delay]{};
        uint32 sent = 0;
        uint32 acked = 0;
        constexpr uint32 Busy = 300;
        for (uint32 revision = 1; revision <= Busy + 4 * Delay; ++revision) {
            const Record settled = flight[revision % Delay];
            flight[revision % Delay] = Record{};
            if (settled.lost) {
                sent = acked;
            } else if (settled.to != 0 && settled.from <= acked) {
                acked = settled.to > acked ? settled.to : acked;
            }

            if (revision <= Busy) {
                for (uint32 change = random.NextUInt32() % 3; change != 0; --change) {
                    const auto key = static_cast<int32>(random.NextUInt32() % 14);
                    if (!set.Erase(key) && set.Count() < 8) {
                        CHECK(set.Add(key));
                    }
                }
            }

            (void)Quantize(rig, &set, server, revision);
            Record record{sent, revision, revision <= Busy && random.NextUInt32() % 3 == 0};
            if (record.lost) {
                ++losses;
            } else {
                CHECK(SendSince(rig, server, client, sent).read);
            }

            sent = revision;
            flight[revision % Delay] = record;
        }

        CHECK(acked > Busy);
        CHECK(rig.schema->IsSame(0, server.View(), client.View()));
    }

    CHECK(losses > 1000);
}

TEST(NetKeyedValue_ReadReplacesAStateWithHistory) {
    SystemAllocator system;
    {
        ScopedNetAllocatorOverride scope(system);
        FieldRig rig(KeyedShape<NetMap<int32, String>>(ValueKind::Map, IntAndString, &LabelMeta));
        REQUIRE(rig.schema);
        SystemAllocator values;
        NetMap<int32, String> map(values);
        for (int32 key = 0; key < 5; ++key) {
            Label(map, values, key, "text");
        }

        StateCell full(*rig.schema);
        StateCell delta(*rig.schema);
        StateCell server(*rig.schema);
        for (StateCell* state : {&full, &delta, &server}) {
            CHECK(Quantize(rig, &map, *state, 1));
        }

        CHECK(map.Erase(0));
        for (StateCell* state : {&full, &delta, &server}) {
            CHECK(Quantize(rig, &map, *state, 2)); // 묘비가 하나 생긴다
        }

        CHECK(map.Erase(1));
        Label(map, values, 2, "other");
        CHECK(Quantize(rig, &map, server, 3));
        CHECK(!SendSince(rig, server, full, 0).delta && SendSince(rig, server, delta, 2).delta);
        CHECK(rig.schema->IsSame(0, server.View(), full.View()));
        CHECK(rig.schema->IsSame(0, server.View(), delta.View()));
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetKeyedValue_ReferenceKeysAreSentAsDeltas) {
    SystemAllocator system;
    const NetValueShape asset{.kind = ValueKind::AssetId};
    FieldRig rig(KeyedShape<NetSet<AssetId>>(ValueKind::Set, One(asset), &CountMeta));
    REQUIRE(rig.schema);
    rig.slackBits = 40 * 128;
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    NetSet<AssetId> set(system);
    const auto assetOf = [](uint64 number) noexcept { return AssetId{{number, 7}}; };
    for (uint64 number = 1; number <= 6; ++number) {
        CHECK(set.Add(assetOf(number)));
    }

    CHECK(Quantize(rig, &set, server, 1));
    CHECK(SendSince(rig, server, client, 0).read);
    CHECK((set.Erase(assetOf(2)) && set.Add(assetOf(9))));
    CHECK(Quantize(rig, &set, server, 2));
    CHECK(SendSince(rig, server, client, 1).delta);
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
}

// 원소가 가리키는 대상이 정해지면 그 원소만 다시 간다.
TEST(NetKeyedValue_ResolvedReferencesAreChangedEntries) {
    SystemAllocator system;
    const NetValueShape parts[] = {IntPart, {.kind = ValueKind::WeakObjectReference}};
    using Map = NetMap<int32, WeakObjectRef<Object>>;
    FieldRig rig(KeyedShape<Map>(ValueKind::Map, parts, &CountMeta));
    REQUIRE(rig.schema);
    CHECK(rig.schema->FieldNode(0).hasObjects);
    rig.slackBits = 40 * 128;
    StateCell server(*rig.schema);
    StateCell client(*rig.schema);
    Map map(system);
    Array<NetReferenceTarget> targets(system);
    rig.context.targets = &targets;
    for (int32 key = 1; key <= 4; ++key) {
        CHECK(map.InsertOrAssign(
            key, WeakObjectRef<Object>(ObjectHandle{1, static_cast<uint32>(key), 1})));
    }

    CHECK(Quantize(rig, &map, server, 1));
    CHECK((targets.Size() == 4 && !targets[3].missing));
    CHECK(SendSince(rig, server, client, 0).read);
    CHECK(map.InsertOrAssign(2, WeakObjectRef<Object>()));
    targets.Clear();
    CHECK(Quantize(rig, &map, server, 2));
    CHECK(targets.Size() == 3);
    const Sent sent = SendSince(rig, server, client, 1);
    CHECK((sent.read && sent.changed && sent.delta));
    CHECK(rig.schema->IsSame(0, server.View(), client.View()));
}

TEST(NetKeyedValue_DroppedTombstonesFallBackToTheFullState) {
    SystemAllocator system;
    FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &CountMeta));
    REQUIRE(rig.schema);
    StateCell server(*rig.schema);
    StateCell old(*rig.schema);
    NetSet<int32> set(system);
    for (int32 key = 0; key < 40; ++key) {
        CHECK(set.Add(key));
    }

    CHECK(Quantize(rig, &set, server, 1));
    CHECK(SendSince(rig, server, old, 0).read);
    // 한 순번에 하나씩 지운다. 묘비는 max(16, 원소 수)까지 남는다.
    for (int32 key = 0; key < 20; ++key) {
        CHECK(set.Erase(key));
        CHECK(Quantize(rig, &set, server, 2 + static_cast<uint32>(key)));
    }

    {
        // 20개까지는 모두 남아 있다. 지운 키 20은 원소 20보다 적지 않아 전체가 간다.
        StateCell client(*rig.schema);
        CHECK(SendSince(rig, server, client, 0).read);
        CHECK(SendSince(rig, server, client, 2).delta && !SendSince(rig, server, client, 1).delta);
    }

    CHECK(set.Erase(20));
    CHECK(Quantize(rig, &set, server, 22)); // 21 > 19: 오래된 것을 버린다
    StateCell client(*rig.schema);
    CHECK(SendSince(rig, server, client, 0).read);
    // 9개(순번 14–22)가 남았다. 13까지 받은 연결은 delta로 되고 12는 전체다.
    CHECK(SendSince(rig, server, client, 13).delta && !SendSince(rig, server, client, 12).delta);
    CHECK(SendSince(rig, server, old, 1).read);
    CHECK(rig.schema->IsSame(0, server.View(), old.View()));

    // 한꺼번에 비우면 묘비를 하나도 남기지 않는다.
    set.Clear();
    CHECK(Quantize(rig, &set, server, 23));
    const Sent cleared = SendSince(rig, server, old, 22);
    CHECK(cleared.read && cleared.changed && !cleared.delta);
    CHECK(rig.schema->IsSame(0, server.View(), old.View()));
}

TEST(NetKeyedValue_AllocationFailuresKeepStateAndHistory) {
    SystemAllocator values;
    SystemAllocator system;
    {
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        const FieldNetMeta meta{.maxCount = 40, .maxElementBytes = 6};
        FieldRig rig(KeyedShape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, &meta));
        REQUIRE(rig.schema);
        NetMap<String, int32> map(values);
        const auto put = [&](StringView text, int32 value) noexcept {
            String key(values);
            CHECK(key.TryAssign(text));
            CHECK(map.InsertOrAssign(Move(key), value));
        };
        for (const char* key : {"a", "b", "c", "d", "e"}) {
            put(StringView(key), 1);
        }

        StateCell server(*rig.schema);
        StateCell first(*rig.schema);
        StateCell client(*rig.schema);
        CHECK(Quantize(rig, &map, server, 1));
        CHECK(SendSince(rig, server, client, 0).read && SendSince(rig, server, first, 0).read);
        CHECK(map.Erase(StringView("a")));
        CHECK(Quantize(rig, &map, server, 2));
        CHECK(map.Erase(StringView("b")));
        put("f", 6);

        // 쓰는 쪽: 어디서 실패해도 상태와 이력이 그대로다.
        rig.context.revision = 3;
        bool done = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 60 && !done; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto quantized = rig.schema->Quantize(0, &map, server.View(), rig.context);
            failing.DisableFailure();
            done = static_cast<bool>(quantized);
            if (!done) {
                ++failures;
                CHECK(quantized.Error() == ErrorCode::OutOfMemory);
                NetBitWriter writer(Span<uint8>(rig.wire, sizeof(rig.wire)));
                rig.schema->WriteSince(0, server.View(), 1, writer, NetAudience::Observer,
                                       rig.context);
                // delta: 바뀐 원소 0(6 bit), 지운 키 하나(6 bit + 길이 3 + 글자 8)
                CHECK(writer.BitPosition() == 1 + 6 + 6 + 3 + 8);
            }
        }

        rig.context.revision = 0;
        CHECK(done && failures > 5);

        // 받는 쪽도 그대로다.
        NetBitWriter writer(Span<uint8>(rig.wire, sizeof(rig.wire)));
        rig.schema->WriteSince(0, server.View(), 1, writer, NetAudience::Observer, rig.context);
        done = false;
        failures = 0;
        for (uint32 attempt = 1; attempt < 60 && !done; ++attempt) {
            NetBitReader reader(writer.View());
            failing.FailOnAttempt(attempt);
            auto read =
                rig.schema->Read(0, reader, client.View(), NetAudience::Observer, rig.context);
            failing.DisableFailure();
            done = static_cast<bool>(read);
            if (!done) {
                ++failures;
                CHECK(read.Error() == ErrorCode::OutOfMemory && reader.HasFailed());
                CHECK(rig.schema->IsSame(0, client.View(), first.View()));
            }
        }

        CHECK(done && failures > 3);
        CHECK(rig.schema->IsSame(0, client.View(), server.View()));
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetKeyedValue_BadInputChangesNothing) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 4};
    FieldRig rig(KeyedShape<NetSet<int32>>(ValueKind::Set, One(IntPart), &meta));
    REQUIRE(rig.schema);
    NetSet<int32> set(system);
    CHECK(set.Add(1) && set.Add(2) && set.Add(3));
    StateCell start(*rig.schema);
    CHECK(Quantize(rig, &set, start, 0));
    // 원소 수 3 bit, 지운 키 수 5 bit, 키는 8 bit 가변 길이다.
    const auto read = [&](bool delta, Span<const int32> keys, Span<const int32> removed,
                          usize cut) noexcept {
        StateCell state(*rig.schema);
        CHECK(Quantize(rig, &set, state, 0));
        NetBitWriter writer(Span<uint8>(rig.wire, sizeof(rig.wire)));
        writer.WriteBool(delta);
        writer.WriteBounded(keys.Size(), 4);
        for (const int32 key : keys) {
            writer.WriteVarInt(key);
        }

        if (delta) {
            writer.WriteBounded(removed.Size(), 16);
            for (const int32 key : removed) {
                writer.WriteVarInt(key);
            }
        }

        NetBitReader reader(writer.View().LeftChop(cut));
        auto done = rig.schema->Read(0, reader, state.View(), NetAudience::Observer, rig.context);
        if (!done) {
            CHECK(reader.HasFailed() && rig.schema->IsSame(0, state.View(), start.View()));
        }

        return done ? (done.Value() ? ErrorCode::None : ErrorCode::NotFound) : done.Error();
    };
    const int32 four[] = {4};
    const int32 fourFive[] = {4, 5};
    const int32 unordered[] = {5, 4};
    const int32 twice[] = {4, 4};
    const int32 one[] = {1};
    const int32 unknown[] = {9};
    const Span<const int32> none;
    CHECK(read(true, four, none, 0) == ErrorCode::None);
    CHECK(read(true, fourFive, one, 0) == ErrorCode::None); // 지운 자리에 든다
    CHECK(read(true, none, unknown, 0) == ErrorCode::NotFound);
    CHECK(read(true, one, none, 0) == ErrorCode::NotFound);  // 바뀌지 않았다
    CHECK(read(true, fourFive, none, 0) == ErrorCode::None); // 5는 자리가 없어 받지 않는다
    CHECK(read(true, unordered, one, 0) == ErrorCode::CorruptData);
    CHECK(read(true, twice, one, 0) == ErrorCode::CorruptData);
    CHECK(read(true, none, unordered, 0) == ErrorCode::CorruptData);
    CHECK(read(true, one, one, 0) == ErrorCode::CorruptData); // 바뀌면서 지워진 키
    CHECK(read(true, fourFive, one, 2) == ErrorCode::CorruptData);
    CHECK(read(false, unordered, none, 0) == ErrorCode::CorruptData);
    CHECK(read(false, fourFive, none, 1) == ErrorCode::CorruptData);
}

TEST(NetKeyedValue_SchemaRules) {
    const auto failure = [](const NetValueShape& shape, StringView text) noexcept {
        FieldRig rig(shape);
        const bool found = rig.error != ErrorCode::None &&
                           StringView(rig.failure.reason).Find(text) != StringView::NotFound;
        CHECK(found);
        return rig.error;
    };
    using Labels = NetMap<int32, String>;
    // 기본 상한은 1,024개이고 문자열은 상한을 정해야 든다.
    CHECK(failure(KeyedShape<Labels>(ValueKind::Map, IntAndString, nullptr), "2097152") ==
          ErrorCode::CapacityExceeded);
    const FieldNetMeta wide{.maxCount = 4, .maxElementBytes = 4000};
    CHECK(failure(KeyedShape<Labels>(ValueKind::Map, IntAndString, &wide), "16384") ==
          ErrorCode::CapacityExceeded);
    FieldRig plain(KeyedShape<NetArray<int32>>(ValueKind::Array, One(IntPart), nullptr));
    REQUIRE(plain.schema);
    CHECK(plain.schema->FieldNode(0).maxCount == 1024);
    const FieldNetMeta most{.maxCount = 20'000};
    FieldRig many(KeyedShape<NetArray<int32>>(ValueKind::Array, One(IntPart), &most));
    CHECK(many.schema && many.schema->Hash() != plain.schema->Hash());

    // 보통 배열과는 다른 배치다.
    FieldRig array(KeyedShape<Array<int32>>(ValueKind::Array, One(IntPart), &CountMeta));
    FieldRig keyed(KeyedShape<NetArray<int32>>(ValueKind::Array, One(IntPart), &CountMeta));
    REQUIRE(array.schema && keyed.schema);
    CHECK(array.schema->Hash() != keyed.schema->Hash());

    // 필드 자체로만 쓴다.
    struct Holder {
        explicit Holder(Allocator& allocator) noexcept : list(allocator) {
        }

        NetArray<int32> list;
    };
    NetValueShape member = KeyedShape<NetArray<int32>>(ValueKind::Array, One(IntPart), nullptr);
    member.address = &MemberAddress<&Holder::list>;
    const FieldNetMeta split{.split = true};
    NetValueShape holder{.id = {9, 1},
                         .name = "holder",
                         .kind = ValueKind::Struct,
                         .type = {9, 2},
                         .children = One(member)};
    CHECK(failure(holder, "must be replicated fields") == ErrorCode::Unsupported);
    holder.net = &split;
    CHECK(failure(holder, "must be replicated fields") == ErrorCode::Unsupported);
}

} // namespace net_keyed_value_tests_file
} // namespace rocks::net::test
