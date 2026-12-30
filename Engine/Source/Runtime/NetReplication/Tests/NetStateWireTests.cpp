#include "../Private/NetStateWire.h"
#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>

// State frame의 문법과, 상대가 틀린 레코드를 보냈을 때의
// 시험이다(Docs/Design/GameNetworking 7.9절).
namespace rocks::net::test {
namespace net_state_wire_tests_file {

using namespace reflection_fixture;

constexpr NetStateHeader Header{.worldEpoch = 0, .revision = 5, .serverTick = 9, .indexBits = 17};

NetFieldMask RoundTrip(const NetFieldMask& mask, uint32 count, usize& bits) noexcept {
    uint8 bytes[128]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    WriteFieldMask(writer, mask, count);
    bits = writer.BitPosition();
    CHECK(!writer.HasOverflowed());
    writer.WriteBits(0x15, 5);
    NetBitReader reader(writer.View());
    const NetFieldMask read = ReadFieldMask(reader, count);
    CHECK(reader.BitPosition() == bits && reader.ReadBits(5) == 0x15 && !reader.HasFailed());
    return read;
}

// 레코드 하나를 손으로 쓴다.
template <class Record>
ErrorCode Send(ClientSide& client, const NetStateHeader& header, Record&& record) noexcept {
    uint8 body[256]{};
    NetPacketWriter packet(Span<uint8>(body), 16);
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
    WriteStateHeader(bits, header);
    record(bits);
    CHECK(packet.EndFrame());
    return ReadPacket(client, packet.Body());
}

void WriteKind(NetBitWriter& bits, NetRecordKind kind, uint32 index) noexcept {
    bits.WriteBits(static_cast<uint8>(kind), NetRecordKindBits);
    bits.WriteBits(index, Header.indexBits);
}

// base를 받은 쪽이 record를 거절하고, 그 뒤로는 맞는 것도 읽지 않다가 비우면 처음부터 받는지 본다.
template <class Base, class Record>
bool Rejects(ReplicationTypes& types, const NetStateHeader& header, Base&& base,
             Record&& record) noexcept {
    ClientSide client(types);
    CHECK(Send(client, Header, base) == ErrorCode::None);
    const usize states = client.replication.Store().Count();
    const bool rejected = Send(client, header, record) == ErrorCode::CorruptData;
    CHECK((client.host.spawned == 1 && client.host.destroyed == 0));
    CHECK((client.host.subobjectsMade == 0 && client.host.subobjectsDestroyed == 0));
    CHECK(Send(client, Header, base) == ErrorCode::CorruptData);
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    CHECK((client.replication.ObjectCount() == 1 && client.host.rolesStored == 0));
    client.replication.Clear(client.context);
    CHECK((client.host.destroyed == 1 && client.replication.ObjectCount() == 0));
    CHECK(Send(client, Header, base) == ErrorCode::None);
    CHECK((client.host.spawned == 2 && client.replication.Store().Count() == states));
    return rejected;
}

// 필드가 하나도 없는 생성이다.
void WriteCreate(NetBitWriter& bits, const NetSchemaTable& table, uint32 index, uint8 generation,
                 Span<const uint32> schemas) noexcept {
    WriteKind(bits, NetRecordKind::Create, index);
    bits.WriteBits(generation, NetObjectId::GenerationBits);
    bits.WriteBits(0, NetRpcStreamBits);
    bits.WriteBool(false); // 소유
    bits.WriteBool(false); // 조종
    bits.WriteBool(false); // 출처
    bits.WriteBounded(schemas.Size() - 1, NetMaxObjectParts - 1);
    for (const uint32 schema : schemas) {
        bits.WriteBounded(schema, table.Count() - 1);
    }

    bits.WriteBool(false); // 구성은 등록 때 그대로다

    for (const uint32 schema : schemas) {
        WriteFieldMask(bits, NetFieldMask{},
                       static_cast<uint32>(table.At(schema)->Schema().Fields().Size()));
    }

    bits.WriteBool(false); // 붙은 RPC가 없다
}

TEST(NetStateWire_FieldMasksRoundTrip) {
    RandomStream random(6102);
    for (const uint32 count : {1u, 2u, 7u, 8u, 9u, 10u, 33u, 63u, 64u, 65u, 128u, 255u, 256u}) {
        NetFieldMask all;
        for (uint32 field = 0; field < count; ++field) {
            all.Set(field);
            NetFieldMask one;
            one.Set(field);
            usize bits = 0;
            CHECK(RoundTrip(one, count, bits) == one);
            CHECK(bits <= (count <= 8 ? count : 2 + count));
            CHECK(count < 64 || bits <= 2 + 9 + 8); // 번호 하나
        }

        usize bits = 0;
        CHECK(RoundTrip(NetFieldMask{}, count, bits) == NetFieldMask{});
        CHECK(RoundTrip(all, count, bits) == all && (count <= 8 || bits == 2));
        for (uint32 trial = 0; trial < 200; ++trial) {
            NetFieldMask mask;
            for (uint32 set = random.NextUInt32Below(count + 1); set != 0; --set) {
                mask.Set(random.NextUInt32Below(count));
            }

            CHECK(RoundTrip(mask, count, bits) == mask);
            CHECK(bits <= (count <= 8 ? count : 2 + count));
        }
    }
}

TEST(NetStateWire_BadFieldMasksAreRejected) {
    const auto read = [](uint32 count, auto&& write) noexcept {
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        write(writer);
        NetBitReader reader(writer.View());
        const NetFieldMask mask = ReadFieldMask(reader, count);
        CHECK(!reader.HasFailed() || mask.IsEmpty());
        return !reader.HasFailed();
    };
    const auto list = [](NetBitWriter& writer, Span<const uint32> fields) noexcept {
        writer.WriteBits(0, 2);
        writer.WriteBounded(fields.Size(), 100);
        for (const uint32 field : fields) {
            writer.WriteBounded(field, 99);
        }
    };
    const uint32 sorted[] = {3, 7, 99};
    const uint32 repeated[] = {3, 3};
    const uint32 backward[] = {7, 3};
    CHECK(read(100, [&](NetBitWriter& writer) noexcept { list(writer, sorted); }));
    CHECK(!read(100, [&](NetBitWriter& writer) noexcept { list(writer, repeated); }));
    CHECK(!read(100, [&](NetBitWriter& writer) noexcept { list(writer, backward); }));
    CHECK(!read(100, [](NetBitWriter& writer) noexcept { writer.WriteBits(3, 2); }));
    CHECK(!read(100, [](NetBitWriter& writer) noexcept { writer.WriteBits(1, 2); })); // 잘림
}

TEST(NetStateWire_BadHeadersAreRejected) {
    const auto reads = [](NetStateHeader header) noexcept {
        uint8 bytes[32]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteStateHeader(writer, header);
        NetBitReader reader(writer.View());
        const NetStateHeader read = ReadStateHeader(reader);
        CHECK(reader.HasFailed() ||
              (read.revision == header.revision && read.serverTick == header.serverTick &&
               read.indexBits == header.indexBits &&
               read.worldEpoch == (header.worldEpoch & 0x0F)));
        return !reader.HasFailed();
    };
    CHECK(reads(Header));
    CHECK(reads({.worldEpoch = 0x3A, .revision = 1, .serverTick = 0, .indexBits = 24}));
    CHECK(!reads({.revision = 0, .indexBits = 17}));
    CHECK(!reads({.revision = NetRevisionPending, .indexBits = 17}));
    CHECK(!reads({.revision = 1, .indexBits = 0}));
    CHECK(!reads({.revision = 1, .indexBits = 25}));
}

TEST(NetStateWire_GuardsFindTheEndOfARecord) {
    for (const uint32 written : {0u, 1u, 9u, 40u}) {
        uint8 bytes[32]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        NetRecordGuardWriter guard(writer, true);
        writer.WriteBits(0, written);
        guard.Finish();
        for (const uint32 readBits : {0u, 1u, 8u, 9u, 40u, 41u}) {
            NetBitReader reader(writer.View());
            NetRecordGuardReader check(reader, true);
            (void)reader.ReadBits(readBits);
            CHECK(check.Finish() == (readBits == written));
            CHECK(reader.HasFailed() == (readBits != written));
        }

        // 길이는 맞고 표식이 틀리다.
        writer.PatchBits(24 + written, 0x5A, 8);
        NetBitReader reader(writer.View());
        NetRecordGuardReader check(reader, true);
        (void)reader.ReadBits(written);
        CHECK(!check.Finish() && reader.HasFailed());
    }
}

// 참조 자리 하나를 쓰고 읽는다. 문법이 틀리면 null과 false다.
bool ReadsReference(const NetObjectReference& reference, uint32 maxObjects) noexcept {
    uint8 bytes[16]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    WriteObjectReference(writer, reference, Header.indexBits);
    writer.WriteBits(0x15, 5);
    NetBitReader reader(writer.View());
    const NetObjectReference read = ReadObjectReference(reader, Header.indexBits, maxObjects);
    if (reader.HasFailed()) {
        CHECK(read.IsNull());
        return false;
    }

    CHECK((read == reference && reader.ReadBits(5) == 0x15));
    return true;
}

TEST(NetStateWire_ReferencesNameOneObject) {
    constexpr uint32 MaxObjects = 1'000;
    CHECK(ReadsReference({}, MaxObjects));
    for (const uint32 index : {1u, 77u, MaxObjects - 1}) {
        CHECK(ReadsReference({.object = NetObjectId(index, 0)}, MaxObjects));
        CHECK(ReadsReference({.object = NetObjectId(index, 3), .part = 1}, MaxObjects));
        CHECK(ReadsReference({.object = NetObjectId(index, 1), .part = NetMaxObjectParts - 1},
                             MaxObjects));
        CHECK(ReadsReference(
            {.object = NetObjectId(index, 2), .part = NetObjectReference::AddedPart + 0xffff},
            MaxObjects));
    }

    // 이 월드에 있을 수 없는 번호다.
    CHECK(!ReadsReference({.object = NetObjectId(MaxObjects, 0)}, MaxObjects));
    CHECK(!ReadsReference({.object = NetObjectId((1u << Header.indexBits) - 1, 0)}, MaxObjects));
    CHECK(!ReadsReference({.object = NetObjectId(5, 0), .part = NetObjectReference::AddedPart},
                          MaxObjects));

    // 0번 객체와 0번 부분은 쓰는 쪽이 만들지 않는다. null은 앞의 bit로 온다.
    for (const uint32 index : {0u, 5u}) {
        uint8 bytes[16]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBool(true);
        writer.WriteBits(index, Header.indexBits);
        writer.WriteBits(1, NetObjectId::GenerationBits);
        writer.WriteBool(index != 0);
        writer.WriteBool(false);
        writer.WriteBounded(0, NetMaxObjectParts - 1);
        NetBitReader reader(writer.View());
        CHECK(ReadObjectReference(reader, Header.indexBits, MaxObjects).IsNull());
        CHECK(reader.HasFailed());
    }
}

TEST(NetStateWire_ForgedRecordsAreRejected) {
    ReplicationTypes types;
    const uint32 writer = types.table.Find(TypeIdOf<ReplicatedWriter>());
    const uint32 inventory = types.table.Find(TypeIdOf<ReplicatedInventory>());
    const uint32 one[] = {writer};
    const uint32 other[] = {inventory};
    const uint32 two[] = {writer, writer};
    const auto create = [&](uint8 generation, Span<const uint32> schemas) noexcept {
        return [&types, generation, schemas](NetBitWriter& bits) noexcept {
            WriteCreate(bits, types.table, 5, generation, schemas);
        };
    };
    ClientSide client(types);
    CHECK(Send(client, Header, create(0, one)) == ErrorCode::None);
    CHECK(client.replication.LastRevision() == 5 && client.replication.LastServerTick() == 9);

    // 같은 객체가 다른 모양으로 온다.
    CHECK(Rejects(types, Header, create(0, one), create(0, other)));
    CHECK(Rejects(types, Header, create(0, one), create(0, two)));

    // 순번이 뒤로 간다.
    NetStateHeader older = Header;
    older.revision = 4;
    CHECK(Rejects(types, older, create(0, one), create(0, one)));

    // 없는 파괴의 까닭, 자리 0, 끝 뒤의 내용이다.
    CHECK(Rejects(types, Header, create(0, one), [](NetBitWriter& bits) noexcept {
        WriteKind(bits, NetRecordKind::Destroy, 5);
        bits.WriteBits(3, NetRecordEndBits);
        bits.WriteBool(false);
    }));
    CHECK(Rejects(types, Header, create(0, one), [](NetBitWriter& bits) noexcept {
        WriteKind(bits, NetRecordKind::Destroy, 0);
        bits.WriteBits(0, NetRecordEndBits);
        bits.WriteBool(false);
    }));
    CHECK(Rejects(types, Header, create(0, one), [](NetBitWriter& bits) noexcept {
        bits.WriteBits(static_cast<uint8>(NetRecordKind::End), NetRecordKindBits);
        bits.WriteBits(0xFFFF, 16);
    }));

    // 생성 뒤에 온 같은 번호의 파괴다. 어느 객체의 것인지 알 수 없다. 앞에 오면 옛 객체의 것이다.
    for (const NetRecordEnd end :
         {NetRecordEnd::Destroyed, NetRecordEnd::OutOfScope, NetRecordEnd::Detached}) {
        const auto destroy = [end](NetBitWriter& bits) noexcept {
            WriteKind(bits, NetRecordKind::Destroy, 5);
            bits.WriteBits(static_cast<uint8>(end), NetRecordEndBits);
            bits.WriteBool(false);
        };
        CHECK(Rejects(types, Header, create(0, one), [&](NetBitWriter& bits) noexcept {
            create(0, one)(bits);
            destroy(bits);
        }));
        CHECK(Rejects(types, Header, create(0, one), [&](NetBitWriter& bits) noexcept {
            create(1, one)(bits);
            destroy(bits);
        }));
        ClientSide reused(types);
        CHECK(Send(reused, Header, create(0, one)) == ErrorCode::None);
        CHECK(Send(reused, Header, [&](NetBitWriter& bits) noexcept {
                  destroy(bits);
                  create(1, other)(bits);
              }) == ErrorCode::None);
        CHECK(reused.host.destroyed + reused.host.detached == 1);
        CHECK(reused.Get<ReplicatedInventory>(NetObjectId(5, 1)) != nullptr);
    }

    // 다른 세대의 생성은 옛 객체를 없애고 만든다.
    CHECK(Send(client, Header, create(1, other)) == ErrorCode::None);
    CHECK(client.replication.ObjectCount() == 1 && client.host.spawned == 2);
    CHECK(client.host.destroyed == 1 && client.stats.Total(StatReplCreateReplaced) == 1);
    CHECK(client.Get<ReplicatedInventory>(NetObjectId(5, 1)) != nullptr);
    CHECK(client.replication.Find(NetObjectId(5, 0)).IsNull());
}

TEST(NetStateWire_ForgedStructuresAreRejected) {
    ReplicationTypes types;
    const uint32 writer = types.table.Find(TypeIdOf<ReplicatedWriter>());
    const uint32 inventory = types.table.Find(TypeIdOf<ReplicatedInventory>());
    const uint32 last = types.table.Count() - 1;
    const uint32 base[] = {inventory, writer, writer};
    struct Added {
        uint32 serial = 0;
        uint32 schema = 0;
        TypeId type{};
        bool typed = false;
    };
    // 역할은 없고 구성만 있는 갱신이다. 값은 없다.
    const auto update = [&](uint64 removed, Span<const Added> added, uint64 changed = 0) noexcept {
        return [last, removed, added, changed](NetBitWriter& bits) noexcept {
            WriteKind(bits, NetRecordKind::Update, 5);
            bits.WriteBool(true);
            bits.WriteBool(false);
            bits.WriteBool(true);
            bits.WriteBool(removed != 0);
            if (removed != 0) {
                bits.WriteBits(removed, 2);
            }

            bits.WriteBounded(added.Size(), NetMaxObjectParts - 3);
            for (const Added& entry : added) {
                bits.WriteBits(entry.serial, NetPartSerialBits);
                bits.WriteBounded(entry.schema, last);
                bits.WriteBool(entry.typed);
                if (entry.typed) {
                    bits.WriteBits(entry.type.high, NetMaxFieldBits);
                    bits.WriteBits(entry.type.low, NetMaxFieldBits);
                }
            }

            NetFieldMask parts;
            parts.words[0] = changed;
            WriteFieldMask(bits, parts, 3 + static_cast<uint32>(added.Size()));
        };
    };
    ClientSide client(types);
    const NetObjectId id(5, 0);
    const auto create = [&](NetBitWriter& bits) noexcept {
        WriteCreate(bits, types.table, 5, 0, base);
    };
    // 생성과 갱신이 한 frame에 온다.
    const auto after = [&](auto&& first, auto&& second) noexcept {
        return [&create, first, second](NetBitWriter& bits) noexcept {
            create(bits);
            first(bits);
            second(bits);
        };
    };
    const Added two[] = {{7, writer}, {9, writer}};
    CHECK(Send(client, Header, create) == ErrorCode::None);
    CHECK(Send(client, Header, update(0, two)) == ErrorCode::None);
    CHECK((client.replication.PartCount(id) == 5 && client.host.subobjectsMade == 2));

    // 번호 0과 겹친 번호, 같은 번호의 다른 타입이다. 앞에 읽은 부분도 객체가 되지 않는다.
    const Added zero[] = {{7, writer}, {0, writer}};
    const Added twice[] = {{7, writer}, {7, writer}};
    const Added other[] = {{7, writer}, {9, inventory}};
    CHECK(Rejects(types, Header, create, update(0, zero)));
    CHECK(Rejects(types, Header, create, update(0, twice)));
    CHECK(Rejects(types, Header, create, after(update(0, two), update(0, other))));

    // 빈 타입과 schema의 타입은 싣지 않는다. 같은 번호의 실제 타입은 바뀌지 않는다.
    const Added empty[] = {{7, writer, {}, true}};
    const Added same[] = {{7, writer, TypeIdOf<ReplicatedWriter>(), true}};
    const Added unknown[] = {{7, writer, TypeId{1, 2}, true}};
    const Added changed[] = {{7, writer, TypeId{1, 3}, true}};
    const Added plain[] = {{7, writer}};
    CHECK(Rejects(types, Header, create, update(0, empty)));
    CHECK(Rejects(types, Header, create, update(0, same)));
    CHECK(Rejects(types, Header, create, after(update(0, unknown), update(0, changed))));
    CHECK(Rejects(types, Header, create, after(update(0, unknown), update(0, plain))));
    CHECK(Rejects(types, Header, create, after(update(0, plain), update(0, unknown))));
    // 모르는 타입은 상대의 잘못이 아니다. 그 부분만 만들지 못한다.
    {
        ClientSide other(types);
        LogCounter logs(types.allocator);
        CHECK(Send(other, Header, create) == ErrorCode::None);
        CHECK(Send(other, Header, update(0, unknown)) == ErrorCode::None);
        CHECK(Send(other, Header, update(0, unknown)) == ErrorCode::None);
        CHECK((logs.errors == 1 && other.host.subobjectsMade == 0));
        CHECK(other.replication.PartCount(id) == 4);
    }

    // 순서가 바뀌어도 번호로 맞춘다. 있던 것은 다시 만들지 않는다.
    const NetStateRef seven = client.replication.StateOf(id, 3);
    const Added swapped[] = {{11, writer}, {7, writer}};
    CHECK(Send(client, Header, update(0b10, swapped)) == ErrorCode::None);
    CHECK((client.replication.StateOf(id, 4) == seven && client.host.subobjectsMade == 3));
    CHECK(client.host.subobjectsDestroyed == 2);
    CHECK(!client.replication.StateOf(id, 2).IsValid());

    // 뺀 부분이 돌아오거나 그 값이 온다. 거절하기 전에 뺀 부분도 host는 듣지 않는다.
    CHECK(Rejects(types, Header, create, after(update(0b10, swapped), update(0b01, swapped))));
    CHECK(
        Rejects(types, Header, create, after(update(0b10, swapped), update(0b10, swapped, 0b100))));
    CHECK(Send(client, Header, update(0b11, {})) == ErrorCode::None);
    CHECK((client.replication.PartCount(id) == 3 && client.replication.Store().Count() == 1));

    // 떼어 낸 객체의 갱신은 모르는 객체의 것이다.
    const auto detach = [](NetBitWriter& bits) noexcept {
        WriteKind(bits, NetRecordKind::Destroy, 5);
        bits.WriteBits(static_cast<uint8>(NetRecordEnd::Detached), NetRecordEndBits);
        bits.WriteBool(false);
    };
    CHECK(Send(client, Header, detach) == ErrorCode::None);
    CHECK((client.host.detached == 1 && client.replication.ObjectCount() == 0));
    CHECK(Send(client, Header, detach) == ErrorCode::None);
    CHECK(client.stats.Total(StatReplDestroyUnknown) == 1);
    CHECK(Send(client, Header, update(0b11, {})) == ErrorCode::CorruptData);
}

} // namespace net_state_wire_tests_file
} // namespace rocks::net::test
