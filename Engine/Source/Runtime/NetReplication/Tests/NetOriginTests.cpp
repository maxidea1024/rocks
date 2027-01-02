#include "../Private/NetOriginWire.h"
#include "../Private/NetStateWire.h"
#include "NetPlaceTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// prefab에서 만드는 객체의 출처와, 에셋을 기다리는 동안의 시험이다(Docs/Design/GameNetworking
// 6.59절).
namespace rocks::net::test {
namespace net_origin_tests_file {

using namespace reflection_fixture;

constexpr Guid House{0x5052, 1};
constexpr Guid Tower{0x5052, 2};
constexpr Guid SomeInstance{0x5052, 3};
constexpr Guid SomeLevel{0x5052, 4};
constexpr uint32 Layout = 0xfeed'beef;
constexpr uint32 IndexBits = 17;
constexpr uint32 GoneRoots[] = {0, 5, 1023};
constexpr uint32 GoneParts[] = {1, 2, 300, 1023};

// 있을 수 있는 모양이다.
constexpr NetObjectOrigin Sound[] = {
    {.prefab = House},
    {.prefab = House, .layout = Layout, .root = 1023},
    {.prefab = House, .layout = Layout, .root = 2, .companion = true},
    {.prefab = House, .layout = 1, .root = 3, .instance = SomeInstance},
    {.prefab = House, .layout = 1, .instance = SomeInstance, .levelInstance = SomeLevel},
    {.prefab = House, .layout = 1, .removed = GoneParts},
    {.prefab = House,
     .layout = 1,
     .root = 6,
     .companion = true,
     .instance = SomeInstance,
     .levelInstance = SomeLevel,
     .removedRoots = GoneRoots,
     .removed = GoneParts},
};

NetObjectId Register(ServerSide& server, const NetObjectDesc& desc) noexcept {
    auto id = server.replication.Register(desc, server.context);
    CHECK(id);
    return id ? id.Value() : NetObjectId{};
}

uint32 Connect(ServerSide& server) noexcept {
    auto connection = server.replication.AddConnection(0);
    CHECK(connection);
    return connection ? connection.Value() : 0;
}

// write가 쓴, 토큰 뒤의 문법을 받아들이는지다.
template <class Write>
bool Reads(Write&& write) noexcept {
    uint8 bytes[256]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    write(writer);
    CHECK(!writer.HasOverflowed());
    NetBitReader reader(writer.View());
    auto read = ReadOriginPlace(reader, PrefabToken(Sound[0]));
    CHECK(read);
    CHECK(static_cast<bool>(read.Value()) == !reader.HasFailed());
    return !reader.HasFailed();
}

TEST(NetOrigin_PlacesRoundTrip) {
    for (const NetObjectOrigin& origin : Sound) {
        CHECK(origin.IsValid());
        uint8 bytes[256]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteOriginPlace(writer, origin);
        writer.WriteBits(0x15, 5);
        const usize bits = writer.BitPosition();
        REQUIRE(!writer.HasOverflowed());
        NetBitReader reader(writer.View());
        auto read = ReadOriginPlace(reader, PrefabToken(origin));
        REQUIRE((read && read.Value()));
        CHECK(read.Value()->Get() == origin);
        CHECK((reader.ReadBits(5) == 0x15 && reader.BitPosition() == bits));

        // 어디서 잘려도 거절한다.
        for (usize size = 0; size * NetBitsPerByte + 5 < bits; ++size) {
            NetBitReader cut(writer.View().Slice(0, size));
            auto partial = ReadOriginPlace(cut, PrefabToken(origin));
            CHECK((partial && !partial.Value() && cut.HasFailed()));
        }

        for (const NetObjectOrigin& other : Sound) {
            CHECK((origin == other) == (&origin == &other));
        }
    }
}

TEST(NetOrigin_UnsoundOriginsAreRefused) {
    constexpr uint32 Zero[] = {0};
    constexpr uint32 Repeated[] = {4, 4};
    constexpr uint32 Backward[] = {5, 4};
    constexpr uint32 Beyond[] = {1024};
    const NetObjectOrigin unsound[] = {
        {.layout = 1}, // 출처가 없는데 나머지가 있다
        {.root = 1},
        {.companion = true},
        {.prefab = House, .root = NetObjectOrigin::MaxRoots},
        {.prefab = House, .levelInstance = SomeLevel},
        {.prefab = House, .removedRoots = Repeated},
        {.prefab = House, .root = 9, .instance = SomeInstance, .removedRoots = Repeated},
        {.prefab = House, .root = 9, .instance = SomeInstance, .removedRoots = Backward},
        {.prefab = House, .root = 9, .instance = SomeInstance, .removedRoots = Beyond},
        {.prefab = House, .root = 5, .instance = SomeInstance, .removedRoots = GoneRoots},
        {.prefab = House, .removed = Zero},
        {.prefab = House, .removed = Repeated},
        {.prefab = House, .removed = Backward},
        {.prefab = House, .removed = Beyond},
    };
    ReplicationTypes types;
    ServerSide server(types);
    auto root = server.Make<ReplicatedWriter>();
    auto part = server.Make<ReplicatedWriter>();
    const NetBasePart parts[] = {{.object = part.Handle()}};
    CHECK(NetObjectOrigin{}.IsValid());
    for (const NetObjectOrigin& origin : unsound) {
        CHECK(!origin.IsValid());
        CHECK(server.replication
                  .Register({.root = root.Handle(), .subobjects = parts, .origin = origin},
                            server.context)
                  .Error() == ErrorCode::InvalidArgument);
    }

    // 딸린 것은 Actor와 자리 둘이다.
    CHECK(server.replication.Register({.root = root.Handle(), .origin = Sound[2]}, server.context)
              .Error() == ErrorCode::InvalidArgument);
    CHECK((server.replication.ObjectCount() == 0));
}

TEST(NetOrigin_ForgedPlacesAreRejected) {
    const auto guid = [](NetBitWriter& bits, const Guid& id) noexcept {
        bits.WriteBits(id.high, NetMaxFieldBits);
        bits.WriteBits(id.low, NetMaxFieldBits);
    };
    const auto list = [](NetBitWriter& bits, uint64 count, Span<const uint64> values) noexcept {
        bits.WriteBool(true);
        bits.WriteVarUInt(count);
        for (const uint64 value : values) {
            bits.WriteVarUInt(value);
        }
    };
    // 인스턴스가 없고 뺀 component가 values인 것이다.
    const auto removed = [&](uint64 count, Span<const uint64> values) noexcept {
        return Reads([&](NetBitWriter& bits) noexcept {
            bits.WriteVarUInt(0);
            bits.WriteBool(false);
            bits.WriteBool(false);
            list(bits, count, values);
        });
    };
    // 루트 5를 만들고 뺀 루트가 values인 것이다.
    const auto roots = [&](uint64 count, Span<const uint64> values) noexcept {
        return Reads([&](NetBitWriter& bits) noexcept {
            bits.WriteVarUInt(5);
            bits.WriteBool(false);
            bits.WriteBool(true);
            guid(bits, SomeInstance);
            bits.WriteBool(false);
            list(bits, count, values);
            bits.WriteBool(false);
        });
    };
    const uint64 sorted[] = {1, 1023};
    const uint64 zero[] = {0, 1};
    const uint64 repeated[] = {7, 7};
    const uint64 backward[] = {7, 6};
    const uint64 beyond[] = {7, 1024};
    const uint64 huge[] = {7, (uint64{1} << 32) + 8}; // 32 bit로 자르면 맞아 보인다
    CHECK((removed(2, sorted) && roots(2, sorted) && roots(2, zero) && !removed(2, zero)));
    for (const Span<const uint64> bad : {Span<const uint64>(repeated), Span<const uint64>(backward),
                                         Span<const uint64>(beyond), Span<const uint64>(huge)}) {
        CHECK((!removed(2, bad) && !roots(2, bad)));
    }

    // 수가 0이거나, 남은 bit나 상한보다 많다.
    for (const uint64 count : {uint64{0}, uint64{200}, uint64{1025}, uint64{1} << 40, ~uint64{0}}) {
        CHECK((!removed(count, sorted) && !roots(count, sorted)));
    }

    const uint64 self[] = {4, 5};
    CHECK(!roots(2, self)); // 만들 루트를 뺐다고 한다

    for (const uint64 root : {uint64{1024}, uint64{1} << 32, ~uint64{0}}) {
        CHECK(!Reads([root](NetBitWriter& bits) noexcept {
            bits.WriteVarUInt(root);
            bits.WriteBits(0, 3);
        }));
    }

    for (const bool level : {false, true}) {
        CHECK(!Reads([&](NetBitWriter& bits) noexcept {
            bits.WriteVarUInt(0);
            bits.WriteBool(false);
            bits.WriteBool(true);
            guid(bits, level ? SomeInstance : Guid{});
            bits.WriteBool(level);
            if (level) {
                guid(bits, Guid{});
            }

            bits.WriteBits(0, 2);
        }));
    }

    // 출처가 있다고 하고 null인 토큰을 준다.
    uint8 bytes[16]{};
    NetBitReader reader{Span<const uint8>(bytes)};
    auto read = ReadOriginPlace(reader, NetToken{});
    CHECK((read && !read.Value() && reader.HasFailed()));
}

// 토큰은 에셋과 구조를 함께 뜻한다.
TEST(NetOrigin_TokensNameThePrefabAndItsLayout) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    NetReceivedTokens tokens(4);
    const NetToken token = PrefabToken(Sound[1]);
    const auto read = [&](NetTokenForm form, uint32 number, const NetToken& content,
                          NetTokenKind kind) noexcept {
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBits(static_cast<uint8>(form), NetTokenFormBits);
        if (form != NetTokenForm::Literal) {
            writer.WriteVarUInt(number);
        }

        if (form != NetTokenForm::Known) {
            WriteTokenContent(writer, content, {});
        }

        NetBitReader reader(writer.View());
        auto got = ReadToken(reader, kind, &names, tokens);
        CHECK(got);
        return got && !reader.HasFailed() && got.Value() == content;
    };
    CHECK(read(NetTokenForm::Define, 1, token, NetTokenKind::Prefab));
    CHECK(read(NetTokenForm::Define, 1, token, NetTokenKind::Prefab));
    CHECK(read(NetTokenForm::Known, 1, token, NetTokenKind::Prefab));
    CHECK(read(NetTokenForm::Literal, 0, token, NetTokenKind::Prefab));
    NetToken changed = token;
    ++changed.layout;
    CHECK(!read(NetTokenForm::Define, 1, changed, NetTokenKind::Prefab));
    CHECK(!read(NetTokenForm::Known, 1, token, NetTokenKind::Asset));
    NetToken empty = token;
    empty.id = Guid{};
    CHECK(!read(NetTokenForm::Literal, 0, empty, NetTokenKind::Prefab));

    NetTokenTable table(8);
    const uint32 number = table.FindOrAdd(token);
    CHECK((number != 0 && table.FindOrAdd(token) == number));
    CHECK(table.FindOrAdd(changed) != number);
    CHECK(table.FindOrAdd(NetToken::Of(NetTokenKind::Asset, token.id)) != number);
}

// 받는 쪽의 host가 서버가 준 출처를 그대로 받는다. 정의를 잃거나 표가 차도 같다.
TEST(NetOrigin_ReachesTheHost) {
    ReplicationTypes types;
    for (const uint32 maxTokens : {65'535u, 1u, 0u}) {
        for (const bool lost : {false, true}) {
            ServerSide server(types, {.maxTokens = maxTokens});
            ClientSide client(types);
            const uint32 connection = Connect(server);
            RootRef<ReplicatedWriter> roots[8];
            RootRef<ReplicatedWriter> places[8];
            NetObjectId ids[8];
            for (usize index = 0; index < 8; ++index) {
                // 마지막은 다른 prefab이다.
                NetObjectOrigin origin = Sound[index < 7 ? index : 1];
                origin.prefab = index < 7 ? House : Tower;
                roots[index] = server.Make<ReplicatedWriter>();
                places[index] = server.Make<ReplicatedWriter>();
                const NetBasePart parts[] = {{.object = places[index].Handle()}};
                ids[index] = Register(
                    server, {.root = roots[index].Handle(), .subobjects = parts, .origin = origin});
                CHECK(server.replication.OriginOf(ids[index]) == origin);
            }

            server.Pass();
            if (lost) {
                // 첫 패킷이 토큰을 정의한다.
                TestPacket packet;
                WritePacket(server, connection, packet);
                REQUIRE(packet.itemCount != 0);
                Resolve(server, connection, packet, false);
            }

            // 하나씩 도착해 host가 받은 것을 견준다.
            uint32 made = 0;
            for (uint32 round = 0; round < 64 && !server.replication.IsSettled(connection);
                 ++round) {
                TestPacket packet;
                WritePacket(server, connection, packet, 140);
                CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
                Resolve(server, connection, packet, true);
                made = client.host.spawned;
            }

            REQUIRE(made == 8);
            for (const NetObjectId id : ids) {
                CHECK(client.replication.OriginOf(id) == server.replication.OriginOf(id));
            }

            REQUIRE(client.host.lastOrigin);
            CHECK(client.host.lastOrigin->Get().prefab != Guid{});
            CHECK(HasConverged(server, client, connection, ids));

            // 다시 보낸 생성은 같은 객체의 갱신이다.
            server.replication.Resend(connection, ids[6]);
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK((client.host.spawned == 8 && client.host.destroyed == 0));

            // 번호를 놓으면 출처도 놓는다.
            server.replication.Unregister(ids[6]);
            CHECK(server.replication.OriginOf(ids[6]).IsNull());
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK(client.replication.OriginOf(ids[6]).IsNull());
        }
    }
}

// 클래스로 만든 객체에는 출처가 없다. 출처가 있던 자리를 다시 써도 같다.
TEST(NetOrigin_IsAbsentForClasses) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 2});
    ClientSide client(types, {.maxObjects = 2});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId first = Register(server, {.root = root.Handle(), .origin = Sound[5]});
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(client.host.lastOrigin);
    CHECK(client.host.lastOrigin->Get() == Sound[5]);
    server.replication.Unregister(first);
    server.Pass();
    (void)Deliver(server, client, connection);
    const NetObjectId second = Register(server, {.root = root.Handle()});
    REQUIRE((second.Index() == first.Index() && second.Generation() != first.Generation()));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.host.spawned == 2 && !client.host.lastOrigin));
    CHECK(server.replication.OriginOf(second).IsNull());
    CHECK(client.replication.OriginOf(second).IsNull());
    CHECK(client.replication.OriginOf(first).IsNull());
}

TEST(NetOrigin_IsShownInTheText) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto place = server.Make<ReplicatedWriter>();
    const NetBasePart parts[] = {{.object = place.Handle()}};
    const NetObjectId id =
        Register(server, {.root = root.Handle(), .subobjects = parts, .origin = Sound[6]});
    server.Pass();
    (void)Deliver(server, client, connection);
    SystemAllocator allocator;
    StringBuilder<256> expected(allocator);
    expected.AppendFormat("  from prefab {} (layout 1), root 6, companion, instance {} in level "
                          "instance {}, without roots 0 5 1023, without components 1 2 300 1023\n",
                          House, SomeInstance, SomeLevel);
    StringBuilder<2048> mine(allocator);
    REQUIRE(server.replication.DescribeObject(id, {}, server.context, mine));
    CHECK(mine.View().Contains(expected.View(), StringComparison::CaseSensitive));
    StringBuilder<2048> theirs(allocator);
    REQUIRE(client.replication.DescribeObject(id, {}, theirs));
    CHECK(theirs.View().Contains(expected.View(), StringComparison::CaseSensitive));
}

// 손으로 쓴 생성 레코드다. 필드는 없다.
struct Forged {
    static constexpr uint32 NoPart = 0xffff'ffffu;

    const NetSchemaTable& table;

    // added가 있으면 그 schema의 부분을 실행 중에 더한 것으로 싣는다.
    ErrorCode Send(ClientSide& client, uint8 generation, const NetObjectOrigin& origin,
                   Span<const uint32> schemas, uint32 added = NoPart) const noexcept {
        uint8 body[512]{};
        NetPacketWriter packet(Span<uint8>(body), 16);
        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
        WriteStateHeader(bits,
                         NetStateHeader{.revision = 5, .serverTick = 9, .indexBits = IndexBits});
        bits.WriteBits(static_cast<uint8>(NetRecordKind::Create), NetRecordKindBits);
        bits.WriteBits(5, IndexBits);
        bits.WriteBits(generation, NetObjectId::GenerationBits);
        bits.WriteBits(0, NetRpcStreamBits);
        bits.WriteBool(false);
        bits.WriteBool(false);
        bits.WriteBool(!origin.IsNull());
        if (!origin.IsNull()) {
            bits.WriteBits(static_cast<uint8>(NetTokenForm::Literal), NetTokenFormBits);
            WriteTokenContent(bits, PrefabToken(origin), {});
            WriteOriginPlace(bits, origin);
        }

        bits.WriteBounded(schemas.Size() - 1, NetMaxObjectParts - 1);
        for (const uint32 schema : schemas) {
            bits.WriteBounded(schema, table.Count() - 1);
        }

        const auto writeNoFields = [&](uint32 schema) noexcept {
            WriteFieldMask(bits, NetFieldMask{},
                           static_cast<uint32>(table.At(schema)->Schema().Fields().Size()));
        };
        bits.WriteBool(added != NoPart);
        if (added != NoPart) {
            if (schemas.Size() > 1) {
                bits.WriteBool(false); // 뺀 기본 부분이 없다
            }

            bits.WriteBounded(1, NetMaxObjectParts - schemas.Size());
            bits.WriteBits(7, NetPartSerialBits);
            bits.WriteBounded(added, table.Count() - 1);
            bits.WriteBool(false);
        }

        for (const uint32 schema : schemas) {
            writeNoFields(schema);
        }

        if (added != NoPart) {
            writeNoFields(added);
        }

        bits.WriteBool(false); // RPC가 없다
        bits.WriteBits(static_cast<uint8>(NetRecordKind::End), NetRecordKindBits);
        CHECK(packet.EndFrame());
        return ReadPacket(client, packet.Body());
    }
};

// 같은 번호와 세대의 생성은 같은 출처여야 한다. 다른 세대면 다른 객체다.
TEST(NetOrigin_CannotChangeUnderOneNumber) {
    ReplicationTypes types;
    const Forged forged{types.table};
    const uint32 one[] = {types.table.Find(TypeIdOf<ReplicatedWriter>())};
    NetObjectOrigin other = Sound[1];
    ++other.layout;
    for (const NetObjectOrigin& second : {NetObjectOrigin{}, Sound[0], Sound[3], other}) {
        ClientSide client(types);
        CHECK(forged.Send(client, 0, Sound[1], one) == ErrorCode::None);
        CHECK(forged.Send(client, 0, Sound[1], one) == ErrorCode::None);
        CHECK(client.host.spawned == 1);
        CHECK(forged.Send(client, 1, second, one) == ErrorCode::None);
        CHECK((client.host.spawned == 2 && client.host.destroyed == 1));
        CHECK(client.replication.OriginOf(NetObjectId(5, 1)) == second);
        CHECK(forged.Send(client, 1, Sound[1], one) == ErrorCode::CorruptData);
        CHECK((client.host.spawned == 2 && client.host.destroyed == 1));
    }
}

// 딸린 것의 부분은 Actor와 자리다. 다른 것을 받으면 이쪽이 돌리는 값을 덮는다.
TEST(NetOrigin_CompanionsHaveTwoParts) {
    ReplicationTypes types;
    const Forged forged{types.table};
    const uint32 writer = types.table.Find(TypeIdOf<ReplicatedWriter>());
    const uint32 place = types.table.Find(TypeIdOf<ReplicatedPlace>());
    const uint32 sound[] = {writer, place};
    const uint32 swapped[] = {place, writer};
    const uint32 plain[] = {writer, writer};
    const uint32 more[] = {writer, place, writer};
    const auto send = [&](Span<const uint32> schemas, bool companion) noexcept {
        ClientSide client(types, {.placementType = TypeIdOf<ReplicatedPlace>()});
        client.host.spawnError = ErrorCode::Busy; // 만들기 전에 정한다
        NetObjectOrigin origin = Sound[1];
        origin.companion = companion;
        const ErrorCode error = forged.Send(client, 0, origin, schemas);
        CHECK(client.host.spawnCalls == (error == ErrorCode::None ? 1u : 0u));
        return error;
    };
    CHECK(send(sound, true) == ErrorCode::None);
    for (const Span<const uint32> schemas :
         {Span<const uint32>(sound).Slice(0, 1), Span<const uint32>(swapped),
          Span<const uint32>(plain), Span<const uint32>(more)}) {
        CHECK(send(schemas, true) == ErrorCode::CorruptData);
        CHECK(send(schemas, false) == ErrorCode::None);
    }
}

// 에셋을 읽는 동안 온 값은 쌓이고, 다 읽으면 마지막 값으로 만든다. 오래 걸려도 객체마다 알리지
// 않는다.
TEST(NetOrigin_WaitsForThePrefab) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedWriter>();
    client.host.loadingPrefab = House;
    LogCounter logs(types.allocator);
    const NetObjectId id = Register(server, {.root = root.Handle(), .origin = Sound[1]});
    const NetObjectId plain = Register(server, {.root = other.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    // 다른 객체는 기다리지 않는다.
    CHECK((client.host.spawned == 1 && !client.replication.Find(plain).IsNull()));
    const auto waits = [&client](NetObjectId which) noexcept {
        Array<NetObjectId> listed(NetAllocator());
        CHECK(client.replication.ListWaitingForAsset(listed));
        bool found = false;
        for (const NetObjectId each : listed) {
            CHECK(client.replication.IsWaitingForAsset(each));
            found = found || each == which;
        }

        CHECK(found == client.replication.IsWaitingForAsset(which));
        return found;
    };
    CHECK((waits(id) && !waits(plain) && !waits(NetObjectId{})));
    CHECK(!waits(NetObjectId(id.Index(), id.Generation() + 1)));
    uint64 now = 1;
    for (int32 speed = 1; speed < 5; ++speed) {
        REQUIRE(server.Get(root).SetSpeed(speed));
        server.Pass();
        (void)Deliver(server, client, connection);
        const uint32 calls = client.host.spawnCalls;
        now += 10'000'000'000;
        CHECK(client.replication.ApplyPending(client.context, now) == 1);
        CHECK(client.host.spawnCalls == calls + 1);
        CHECK(client.stats.Value(StatReplAssetWaiting) == 1);
    }

    CHECK((logs.warnings == 0 && logs.errors == 0));
    CHECK(client.stats.Total(StatReplApplyRetry) == 0);
    SystemAllocator allocator;
    StringBuilder<2048> text(allocator);
    REQUIRE(client.replication.DescribeObject(id, {}, text));
    CHECK(text.View().Contains("waits for its prefab to load", StringComparison::CaseSensitive));

    client.host.loadingPrefab = Guid{};
    CHECK(client.replication.ApplyPending(client.context, now) == 0);
    CHECK(client.stats.Value(StatReplAssetWaiting) == 0);
    CHECK((!waits(id) && client.host.givenUp == 0));
    REQUIRE(client.Get<ReplicatedWriter>(id) != nullptr);
    CHECK(client.Get<ReplicatedWriter>(id)->speed == 4);
    const NetObjectId both[] = {id, plain};
    CHECK(HasConverged(server, client, connection, both));

    // 읽고 난 뒤에 만들지 못하면 그때부터 센다.
    auto late = server.Make<ReplicatedWriter>();
    const NetObjectId lateId = Register(server, {.root = late.Handle(), .origin = Sound[1]});
    client.host.loadingPrefab = House;
    server.Pass();
    (void)Deliver(server, client, connection);
    now += 60'000'000'000;
    CHECK(client.replication.ApplyPending(client.context, now) == 1);
    CHECK(waits(lateId));
    client.host.loadingPrefab = Guid{};
    client.host.spawnError = ErrorCode::Busy;
    now += 60'000'000'000;
    CHECK(client.replication.ApplyPending(client.context, now) == 1);
    CHECK((logs.warnings == 0 && client.stats.Value(StatReplAssetWaiting) == 0));
    CHECK(!waits(lateId)); // 에셋은 다 읽었다
    for (uint32 step = 0; step < 24; ++step) {
        now += 200'000'000;
        CHECK(client.replication.ApplyPending(client.context, now) == 1);
    }

    CHECK(logs.warnings == 0);
    now += 200'000'000;
    CHECK(client.replication.ApplyPending(client.context, now) == 1);
    CHECK((logs.warnings == 1 && logs.errors == 0));
    client.host.spawnError = ErrorCode::None;
    CHECK(client.replication.ApplyPending(client.context, now) == 0);
}

// 기다리는 동안 서버가 없앴으면 만들지 않는다. 떼어 냈으면 만든 뒤에 놓는다.
TEST(NetOrigin_EndsWhileThePrefabLoads) {
    ReplicationTypes types;
    enum class End {
        Destroyed,
        Detached,
        Cleared,
        Reused
    };
    for (const End end : {End::Destroyed, End::Detached, End::Cleared, End::Reused}) {
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types, {.maxObjects = 2});
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(root).SetSpeed(6));
        client.host.loadingPrefab = House;
        const NetObjectId id = Register(server, {.root = root.Handle(), .origin = Sound[1]});
        server.Pass();
        (void)Deliver(server, client, connection);
        if (end == End::Destroyed) {
            server.replication.Unregister(id);
        } else {
            server.replication.StopReplication(id, server.context);
        }

        for (uint32 round = 0; round < 4; ++round) {
            server.Pass();
            (void)Deliver(server, client, connection);
        }

        CHECK(server.replication.AwaitingReuse() == 0);
        CHECK(client.replication.ObjectCount() == (end == End::Destroyed ? 0u : 1u));
        // 떼어 낸 것도 만든 뒤에 놓으므로 아직 기다린다.
        CHECK(client.replication.IsWaitingForAsset(id) == (end != End::Destroyed));
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        auto next = server.Make<ReplicatedWriter>();
        if (end == End::Cleared) {
            client.replication.Clear(client.context);
        } else if (end == End::Reused) {
            const NetObjectId nextId = Register(server, {.root = next.Handle()});
            REQUIRE(nextId.Index() == id.Index());
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK(client.Get<ReplicatedWriter>(nextId) != nullptr);
            CHECK(client.replication.OriginOf(nextId).IsNull());
        }

        const bool lost = end == End::Cleared || end == End::Reused;
        CHECK(client.replication.IsWaitingForAsset(id) == (end == End::Detached));
        CHECK((logs.errors == (lost ? 1u : 0u) && logs.warnings == 0));
        CHECK(text.View().Contains("was still loading", StringComparison::CaseSensitive) == lost);
        CHECK(client.stats.Total(StatReplDetachedUnfinished) == (lost ? 1.0 : 0.0));
        client.host.loadingPrefab = Guid{};
        CHECK(client.replication.ApplyPending(client.context, 1) == 0);
        CHECK(client.stats.Value(StatReplAssetWaiting) == 0);
        CHECK(client.host.detached == (end == End::Detached ? 1u : 0u));
        CHECK(client.host.spawned == (end == End::Detached || end == End::Reused ? 1u : 0u));
        if (end == End::Detached) {
            auto kept = client.registry.Resolve<ReplicatedWriter>(client.host.access,
                                                                  client.host.lastDetached);
            REQUIRE(kept);
            CHECK(kept.Value().Get().Value()->speed == 6);
        }
    }
}

// 에셋을 읽는 부모를 기다리는 자식도 알리지 않는다. 자식의 자식도 같다. 다 읽으면 함께 나타난다.
TEST(NetOrigin_ChildrenWaitQuietlyForALoadingParent) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.loadingPrefab = House;
    const uint32 parent = rig.Add(0, 1, Sound[1]);
    const uint32 child = rig.Add(parent, 2);
    const uint32 grandchild = rig.Add(child, 3);
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    for (uint32 round = 0; round < 4; ++round) {
        CHECK(rig.Apply(PlaceRig::LimitMs) == 3);
    }

    CHECK((logs.warnings == 0 && logs.errors == 0));
    CHECK(rig.client.stats.Value(StatReplAssetWaiting) == 1);
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 2);
    CHECK((!rig.IsFinished(child) && !rig.IsFinished(grandchild)));
    rig.client.host.loadingPrefab = Guid{};
    CHECK(rig.Apply() == 0);
    CHECK((rig.IsPlaced(parent) && rig.IsPlaced(child) && rig.IsPlaced(grandchild)));
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 쓸 수 없는 에셋은 host가 에셋마다 한 번 알린다. 구조가 다르면 콘텐츠가 다르다는 뜻이다.
TEST(NetOrigin_UnusablePrefabsAreReportedByTheHost) {
    ReplicationTypes types;
    struct Case {
        ErrorCode error;
        bool hasOrigin;
        uint32 logged;
    };
    for (const Case& given :
         {Case{ErrorCode::NotFound, true, 0}, Case{ErrorCode::NotFound, false, 1},
          Case{ErrorCode::NotReady, false, 1}, Case{ErrorCode::TypeMismatch, true, 1},
          Case{ErrorCode::InvalidArgument, true, 1}}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        client.host.spawnError = given.error;
        LogCounter logs(types.allocator);
        const NetObjectId id =
            Register(server, {.root = root.Handle(),
                              .owner = given.hasOrigin ? connection : 0,
                              .origin = given.hasOrigin ? Sound[1] : NetObjectOrigin{}});
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((logs.errors == given.logged && logs.warnings == 0));
        CHECK(client.replication.HasTypeMismatch() == (given.error == ErrorCode::TypeMismatch));
        const RegistryHost::GivenUp& gone = client.host.lastGivenUp;
        CHECK((client.host.givenUp == 1 && gone.id == id && gone.error == given.error));
        CHECK((gone.owned == given.hasOrigin && gone.type == TypeIdOf<ReplicatedWriter>()));
        CHECK(!client.replication.IsWaitingForAsset(id));

        // 다시 만들려 하지 않는다. 그 뒤의 레코드는 읽어서 버린다.
        client.host.spawnError = ErrorCode::None;
        REQUIRE(server.Get(root).SetSpeed(3));
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK(client.replication.ApplyPending(client.context, 1) == 0);
        CHECK((client.host.spawnCalls == 1 && client.host.spawned == 0));
        server.replication.Unregister(id);
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((client.replication.ObjectCount() == 0 && logs.errors == given.logged));
        CHECK(client.host.givenUp == 1);
    }
}

// 등록과 읽기의 어느 할당이 실패해도 남는 것이 없고, 다시 하면 된다.
TEST(NetOrigin_EveryAllocationMayFail) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    ServerSide server(types);
    auto root = server.Make<ReplicatedWriter>();
    auto place = server.Make<ReplicatedWriter>();
    const NetBasePart parts[] = {{.object = place.Handle()}};
    const NetObjectDesc desc{.root = root.Handle(), .subobjects = parts, .origin = Sound[6]};
    NetObjectId id;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt < 100 && id == NetObjectId{}; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = server.replication.Register(desc, server.context);
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!made) {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(server.replication.ObjectCount() == 0);
            ++failures;
        } else if (reached) {
            server.replication.Unregister(made.Value());
        } else {
            id = made.Value();
        }
    }

    REQUIRE((failures >= 3 && id != NetObjectId{}));
    server.Pass();
    failures = 0;
    bool reached = true;
    for (uint32 attempt = 1; attempt < 200 && reached; ++attempt) {
        ClientSide client(types);
        const uint32 connection = Connect(server);
        TestPacket packet;
        WritePacket(server, connection, packet);
        REQUIRE(packet.itemCount == 2); // 토큰과 레코드
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(client, packet.Body());
        reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        Resolve(server, connection, packet, error == ErrorCode::None);
        if (error != ErrorCode::None) {
            CHECK(error == ErrorCode::OutOfMemory);
            ++failures;
            // 읽지 못한 패킷은 잃은 것이다. 비우고 처음부터 받아도, 그대로 다시 받아도 된다.
            if (attempt % 2 == 0) {
                client.replication.Clear(client.context);
            }

            (void)Deliver(server, client, connection);
        }

        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK(client.replication.OriginOf(id) == Sound[6]);
        REQUIRE(client.host.lastOrigin);
        CHECK(client.host.lastOrigin->Get() == Sound[6]);
        CHECK(HasConverged(server, client, connection, Span<const NetObjectId>(&id, 1)));
        client.replication.Clear(client.context);
        server.replication.RemoveConnection(connection);
    }

    CHECK((failures >= 3 && !reached));
}

// 부모가 에셋을 읽은 시간은 자식의 기한에 넣지 않는다. 다 읽은 바로 그때 알리거나 놓지 않는다.
TEST(NetOrigin_LoadingDoesNotUseUpTheTimeOfChildren) {
    ReplicationTypes types;
    // 읽은 뒤에도 부모를 만들지 못한다.
    {
        PlaceRig rig(types);
        rig.client.host.loadingPrefab = House;
        const uint32 parent = rig.Add(0, 1, Sound[1]);
        const uint32 child = rig.Add(parent, 2);
        CHECK(rig.Exchange() == ErrorCode::None);
        LogCounter logs(types.allocator);
        // 기한이 지나기 직전에 다 읽는다. 앞에서 한 번 새로 센 것과 겹치지 않는다.
        CHECK((rig.Apply(1) == 2 && rig.Apply(PlaceRig::LimitMs * 2 - 1) == 2));
        rig.client.host.loadingPrefab = Guid{};
        rig.client.host.spawnError = ErrorCode::Busy;
        CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs - 1) == 2));
        CHECK((logs.warnings == 0 && logs.errors == 0));
        CHECK(rig.Apply(1) == 2);
        CHECK((logs.warnings == 2 && logs.errors == 0)); // 부모와 자식의 까닭이 다르다
        CHECK((rig.Apply(PlaceRig::LimitMs) == 2 && logs.warnings == 2));
        rig.client.host.spawnError = ErrorCode::None;
        CHECK((rig.Apply() == 0 && rig.IsPlaced(child)));
    }

    // 떼어 낼 자식이다. 읽은 부모가 이번에는 오지 않을 것을 기다린다.
    for (const bool toldBefore : {false, true}) {
        PlaceRig rig(types);
        rig.client.host.loadingPrefab = House;
        const uint32 missing = rig.Add();
        rig.Pause(missing);
        const uint32 parent = rig.Add(missing, 1, Sound[1]);
        const uint32 child = rig.Add(parent, 2);
        if (toldBefore) {
            // 부모가 늦게 와서 자식은 이미 한 번 알렸다.
            rig.Pause(parent);
            CHECK(rig.Exchange() == ErrorCode::None);
            CHECK((rig.Apply() == 1 && rig.Apply(PlaceRig::LimitMs) == 1));
            CHECK(
                rig.server.replication.SetFilter(rig.IdOf(parent), NetObjectFilter::Always, false));
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(child);
        rig.Settle();
        for (uint32 round = 0; round < 4; ++round) {
            CHECK(rig.Apply(PlaceRig::LimitMs) == 2);
        }

        rig.client.host.loadingPrefab = Guid{};
        CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs - 1) == 2));
        CHECK((!rig.IsReleased(child) && !rig.IsFinished(child)));
        CHECK(rig.Apply(1) == 1);
        CHECK((rig.IsReleased(child) && rig.client.host.detached == 1));
    }
}

// 부모의 에셋을 쓸 수 없었으면, 자식의 오류는 그때부터 5초 뒤에 한 번이다.
TEST(NetOrigin_ChildrenOfUnusablePrefabsAreReportedOnce) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.loadingPrefab = House;
    const uint32 parent = rig.Add(0, 1, Sound[1]);
    const uint32 child = rig.Add(parent, 2);
    CHECK(rig.Exchange() == ErrorCode::None);
    LogCounter logs(types.allocator);
    CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs * 3) == 2));
    rig.client.host.loadingPrefab = Guid{};
    rig.client.host.spawnError = ErrorCode::NotFound;
    CHECK((rig.Apply() == 1 && rig.Apply(PlaceRig::LimitMs - 1) == 1));
    CHECK((logs.warnings == 0 && logs.errors == 0));
    CHECK((rig.Apply(1) == 1 && rig.Apply(PlaceRig::LimitMs) == 1));
    CHECK((logs.warnings == 0 && logs.errors == 1));
    rig.client.host.spawnError = ErrorCode::None;
    rig.Move(child, 0, 7);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0 && rig.IsPlaced(child)));
}

// 기다리는 동안 부모를 바꾸면 새 부모에게 바로 붙는다. 기다리는 것 자신의 부모가 바뀌어도 같다.
TEST(NetOrigin_ParentsMayChangeWhileThePrefabLoads) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.loadingPrefab = House;
    const uint32 loading = rig.Add(0, 1, Sound[1]);
    const uint32 other = rig.Add(0, 5);
    const uint32 child = rig.Add(loading, 2);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 2));
    rig.Move(child, other, 3);
    rig.Move(loading, child, 4);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1));
    CHECK((rig.IsPlaced(other) && rig.IsPlaced(child) && !rig.IsLive(loading)));
    rig.client.host.loadingPrefab = Guid{};
    CHECK((rig.Apply() == 0 && rig.IsPlaced(loading)));
}

// 기다리는 동안 바뀐 것은 모두 만들 때 한꺼번에 적용한다.
TEST(NetOrigin_ChangesWhileThePrefabLoadsAreKept) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto base = server.Make<ReplicatedWriter>();
    auto first = server.Make<ReplicatedWriter>();
    auto second = server.Make<ReplicatedWriter>();
    const NetBasePart parts[] = {{.object = base.Handle()}};
    client.host.loadingPrefab = House;
    const NetObjectId id =
        Register(server, {.root = root.Handle(), .subobjects = parts, .origin = Sound[1]});
    const NetObjectId ids[] = {id};
    const auto exchange = [&]() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
    };
    exchange();

    // 소유와 조종이 바뀐다.
    REQUIRE(server.replication.SetOwner(id, connection));
    REQUIRE(server.replication.SetController(id, connection));
    exchange();
    // 부분을 더하고, 더한 것과 기본 부분을 뺀다.
    REQUIRE(server.replication.AddSubobject(id, first.Handle(), server.context));
    exchange();
    REQUIRE(server.replication.RemoveSubobject(first.Handle()));
    REQUIRE(server.replication.AddSubobject(id, second.Handle(), server.context));
    REQUIRE(server.Get(second).SetSpeed(9));
    REQUIRE(server.replication.RemoveSubobject(base.Handle()));
    exchange();
    CHECK((client.host.spawned == 0 && client.host.subobjectsMade == 0));
    CHECK(client.host.roleChanges == 0);
    client.host.loadingPrefab = Guid{};
    CHECK(client.replication.ApplyPending(client.context, 1) == 0);
    // 처음부터 그 역할이다. 바뀌었다고 알리지 않는다.
    CHECK((client.host.spawned == 1 && client.host.lastOwned));
    CHECK((client.host.lastRole == NetRole::Controlling && client.host.roleChanges == 0));
    CHECK((client.host.subobjectsMade == 1 && client.Get<ReplicatedWriter>(id, 2)->speed == 9));
    CHECK(client.Get<ReplicatedWriter>(id, 1) == nullptr);
    CHECK(HasConverged(server, client, connection, ids));

    // 범위를 나갔다 돌아온다. 나간 것은 만들지 않고, 돌아온 것은 다시 기다린다.
    for (const bool keep : {false, true}) {
        REQUIRE(server.replication.SetFilter(id, NetObjectFilter::Always, keep));
        const uint32 other = Connect(server);
        ClientSide late(types);
        late.host.loadingPrefab = House;
        REQUIRE(server.replication.SetOwner(id, other));
        server.Pass();
        (void)Deliver(server, late, other);
        CHECK((late.replication.ObjectCount() == 1 && late.host.spawned == 0));
        REQUIRE(server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, keep));
        REQUIRE(server.replication.SetOwner(id, 0));
        server.Pass();
        (void)Deliver(server, late, other);
        CHECK(late.replication.ObjectCount() == (keep ? 1u : 0u));
        CHECK(late.replication.ApplyPending(late.context, 1) == (keep ? 1u : 0u));
        REQUIRE(server.Get(second).SetSpeed(keep ? 11 : 10));
        server.Pass();
        REQUIRE(server.replication.SetOwner(id, other));
        (void)Deliver(server, late, other);
        CHECK((late.replication.ObjectCount() == 1 && late.host.spawned == 0));
        late.host.loadingPrefab = Guid{};
        CHECK(late.replication.ApplyPending(late.context, 2) == 0);
        REQUIRE(late.Get<ReplicatedWriter>(id, 2) != nullptr);
        CHECK(late.Get<ReplicatedWriter>(id, 2)->speed == (keep ? 11 : 10));
        CHECK((late.host.spawned == 1 && late.host.destroyed == 0));
        CHECK(HasConverged(server, late, other, ids));
        server.replication.RemoveConnection(other);
    }
}

// 한 패킷에 들어가지 않는 생성은 메시지로 간다. 출처도 함께 간다.
TEST(NetOrigin_LargeCreationsCarryTheOrigin) {
    ReplicationTypes types;
    for (const bool loading : {false, true}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        for (int32 value = 0; value < 900; ++value) {
            REQUIRE(server.Get(root).order.TryPushBack(value));
        }

        client.host.loadingPrefab = loading ? House : Guid{};
        const NetObjectId id = Register(server, {.root = root.Handle(), .origin = Sound[5]});
        const NetObjectId ids[] = {id};
        server.Pass();
        (void)Deliver(server, client, connection, NetMaxBodyBytes);
        CHECK(server.stats.Total(StatReplLargeRecords) == 1);
        CHECK(client.host.spawned == (loading ? 0u : 1u));
        CHECK(client.replication.OriginOf(id) == Sound[5]);
        client.host.loadingPrefab = Guid{};
        CHECK(client.replication.ApplyPending(client.context, 1) == 0);
        REQUIRE(client.host.lastOrigin);
        CHECK(client.host.lastOrigin->Get() == Sound[5]);
        CHECK(HasConverged(server, client, connection, ids));
    }
}

// 딸린 것에는 부분을 더할 수 없다. 자리가 먼저 없어지는 것은 된다.
TEST(NetOrigin_CompanionsTakeNoParts) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto place = server.Make<ReplicatedWriter>();
    auto more = server.Make<ReplicatedWriter>();
    const NetBasePart parts[] = {{.object = place.Handle()}};
    const NetObjectId id =
        Register(server, {.root = root.Handle(), .subobjects = parts, .origin = Sound[2]});
    const NetObjectId ids[] = {id};
    CHECK(server.replication.AddSubobject(id, more.Handle(), server.context).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(server.replication.Parts(id).Size() == 2);
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(server.replication.RemoveSubobject(place.Handle()));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.host.subobjectsDestroyed == 1 && client.host.destroyed == 0));
    CHECK(HasConverged(server, client, connection, ids));

    // 받는 쪽도 더한 부분이 실린 레코드를 거절한다.
    const uint32 writer = types.table.Find(TypeIdOf<ReplicatedWriter>());
    const uint32 schemas[] = {writer, types.table.Find(TypeIdOf<ReplicatedPlace>())};
    const Forged forged{types.table};
    for (const bool companion : {false, true}) {
        for (const bool update : {false, true}) {
            ClientSide other(types, {.placementType = TypeIdOf<ReplicatedPlace>()});
            other.host.spawnError = ErrorCode::Busy;
            NetObjectOrigin origin = Sound[1];
            origin.companion = companion;
            if (update) {
                CHECK(forged.Send(other, 0, origin, schemas) == ErrorCode::None);
            }

            // 갱신이 아니라 다시 온 생성이어도 부분의 목록은 같은 곳에서 읽는다.
            const ErrorCode error = forged.Send(other, 0, origin, schemas, writer);
            CHECK(error == (companion ? ErrorCode::CorruptData : ErrorCode::None));
            CHECK(other.replication.PartCount(NetObjectId(5, 0)) ==
                  (companion ? (update ? 2u : 0u) : 3u));
        }
    }
}

// 출처가 없으면 읽을 에셋이 없다. 기다리지 않고 버린다.
TEST(NetOrigin_NotReadyWithoutAPrefabIsAnError) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    client.host.spawnError = ErrorCode::NotReady;
    LogCounter logs(types.allocator);
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((logs.errors == 1 && client.host.spawnCalls == 1));
    CHECK(client.replication.ApplyPending(client.context, 1) == 0);
    CHECK((client.stats.Value(StatReplAssetWaiting) == 0 && client.host.spawnCalls == 1));
    SystemAllocator allocator;
    StringBuilder<2048> text(allocator);
    REQUIRE(client.replication.DescribeObject(id, {}, text));
    CHECK(text.View().Contains("started here (NotReady)", StringComparison::CaseSensitive));
}

// 남길 객체를 만들지 못한 채 비우면 알린다. 위반으로 멈춘 뒤에 비워도 같다.
TEST(NetOrigin_ClearingReportsWhatWasNotKept) {
    ReplicationTypes types;
    enum class State {
        Loading,
        Discarded,
        Unstarted
    };
    for (const bool violated : {false, true}) {
        for (const State state : {State::Loading, State::Discarded, State::Unstarted}) {
            PlaceRig rig(types);
            const uint32 missing = rig.Add();
            rig.Pause(missing);
            rig.client.host.loadingPrefab = state == State::Loading ? House : Guid{};
            rig.client.host.spawnError =
                state == State::Discarded ? ErrorCode::NotFound : ErrorCode::None;
            const uint32 label = rig.Add(state == State::Unstarted ? missing : 0, 3, Sound[1]);
            CHECK(rig.Exchange() == ErrorCode::None);
            rig.Stop(label, false);
            TestPacket last;
            rig.Write(last);
            CHECK(rig.Read(last) == ErrorCode::None);
            if (violated) {
                // 딸린 것인데 부분이 하나다.
                NetObjectOrigin origin = Sound[1];
                origin.companion = true;
                const uint32 one[] = {types.table.Find(TypeIdOf<ReplicatedWriter>())};
                CHECK(Forged{types.table}.Send(rig.client, 0, origin, one) ==
                      ErrorCode::CorruptData);
            }

            LogCounter logs(types.allocator);
            rig.client.replication.Clear(rig.client.context);
            const bool counted = state != State::Discarded;
            CHECK(logs.errors + logs.warnings == (counted ? 1u : 0u));
            CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == (counted ? 1.0 : 0.0));
            CHECK((rig.client.replication.ObjectCount() == 0 && !rig.IsLive(label)));
        }
    }
}

} // namespace net_origin_tests_file
} // namespace rocks::net::test
