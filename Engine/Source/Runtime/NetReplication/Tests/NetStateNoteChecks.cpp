#include "NetStateNoteChecks.h"

#include "../Private/NetRpcWire.h"
#include "../Private/NetStateWire.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/Test.h>
#include <NetTransport/NetFrameReader.h>

namespace rocks::net::test {
namespace {

constexpr uint32 RecordGuardLengthBits = 24; // NetRecordGuardWriter
constexpr uint32 MaxObjects = NetObjectId::MaxIndex + 1;

NetBitReader At(Span<const uint8> content, usize bit) noexcept {
    NetBitReader reader(content);
    reader.SkipBits(bit);
    return reader;
}

// 나머지가 byte 맞춤이나 빈 레코드의 0뿐인지다.
bool IsPadding(NetBitReader rest) noexcept {
    while (rest.RemainingBits() != 0) {
        if (rest.ReadBool()) {
            return false;
        }
    }

    return true;
}

NetRecordKind KindOf(NetNotedAction action) noexcept {
    return action == NetNotedAction::Create    ? NetRecordKind::Create
           : action == NetNotedAction::Destroy ? NetRecordKind::Destroy
                                               : NetRecordKind::Update;
}

void CheckField(const NetSchemaTable& table, const NetSchemaNames& names, Span<const uint8> content,
                const NetStateNote& note) noexcept {
    REQUIRE(note.schema < table.Count());
    const NetNamedType* type = names.TypeAt(note.schema);
    REQUIRE(type != nullptr);
    REQUIRE(note.number < type->fields.Size());
    const NetNamedField& field = type->fields[note.number];
    if (!field.isReadable) {
        return;
    }

    SystemAllocator allocator;
    StringBuilder<128> text(allocator);
    CHECK(DescribeNetNoteValue(field, note, content, text));
    // 자리가 어긋나면 값 대신 16진수가 나온다.
    CHECK(!text.View().StartsWith("0x"));
}

void CheckItem(const NetRpcItem& item, const NetBitReader& reader,
               const NetStateNote& note) noexcept {
    CHECK(!reader.HasFailed());
    CHECK(reader.BitPosition() + (item.live ? item.length : 0) == usize{note.start} + note.bits);
    CHECK(item.reliable == note.isReliable && item.live == !note.isEmpty);
    CHECK((!item.live || (item.number == note.number && item.part == note.part)));
}

void CheckRpcNumber(const NetSchemaTable& table, const NetStateNote& note) noexcept {
    if (!note.isEmpty) {
        REQUIRE(note.schema < table.Count());
        CHECK(note.number < table.At(note.schema)->Rpcs().Size());
    }
}

} // namespace

uint32 CheckStateNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                       Span<const uint8> content, Span<const uint8> note, bool isMessage) noexcept {
    NetBitReader head(content);
    head.SkipBits(isMessage ? NetBitsPerByte : 0);
    const NetStateHeader header = ReadStateHeader(head);
    CHECK(!head.HasFailed());
    usize end = head.BitPosition();
    usize lastField = 0; // 이 부분에서 앞 필드의 끝. 0이면 아직 없다
    uint32 count = 0;
    NetStateNoteReader notes(note, content.Size() * NetBitsPerByte);
    NetStateNote item;
    while (notes.Next(item)) {
        ++count;
        if (item.kind != NetNoteKind::Field) {
            lastField = 0;
        }

        if (item.kind == NetNoteKind::Record) {
            CHECK(item.start == end);
            NetBitReader reader = At(content, item.start);
            CHECK(reader.ReadBits(NetRecordKindBits) == static_cast<uint64>(KindOf(item.action)));
            CHECK(reader.ReadBits(header.indexBits) == item.object.Index());
            if (item.action == NetNotedAction::Create) {
                NetBitReader guarded = reader;
                // net.debug.record_guards가 켜져 있으면 앞에 레코드의 길이가 있다.
                guarded.SkipBits(RecordGuardLengthBits);
                CHECK((reader.ReadBits(NetObjectId::GenerationBits) == item.object.Generation() ||
                       guarded.ReadBits(NetObjectId::GenerationBits) == item.object.Generation()));
            }

            end = usize{item.start} + item.bits;
        } else if (item.kind == NetNoteKind::Field) {
            // 한 부분의 필드는 이어져 있다. 값을 풀지 못하는 것의 자리와 길이도 이것으로 본다.
            CHECK((lastField == 0 || item.start == lastField));
            lastField = usize{item.start} + item.bits;
            CheckField(table, names, content, item);
        } else if (item.kind == NetNoteKind::Rpc) {
            NetBitReader reader = At(content, item.start);
            CHECK(reader.ReadBool());
            const NetRpcItem rpc = ReadRecordRpc(reader);
            CheckItem(rpc, reader, item);
            CheckRpcNumber(table, item);
        }
    }

    CHECK(!notes.HasFailed());
    CHECK(count != 0);
    CHECK(IsPadding(At(content, end)));
    return count;
}

uint32 CheckRpcNotes(const NetSchemaTable& table, Span<const uint8> content,
                     Span<const uint8> note) noexcept {
    NetBitReader head(content);
    const NetRpcHeader header = ReadRpcHeader(head);
    usize end = head.BitPosition();
    uint32 count = 0;
    NetStateNoteReader notes(note, content.Size() * NetBitsPerByte);
    NetStateNote item;
    Optional<RpcTime> time;
    while (notes.Next(item)) {
        ++count;
        CHECK(item.kind == NetNoteKind::Rpc && item.isLoose);
        CHECK(item.start == end);
        NetBitReader reader = At(content, item.start);
        CHECK(reader.ReadBool());
        const NetRpcItem rpc =
            ReadRpcItem(reader, header.indexBits, MaxObjects, time ? &*time : nullptr);
        if (rpc.live) {
            time = rpc.time;
        }

        CheckItem(rpc, reader, item);
        CHECK(rpc.object == item.object);
        CheckRpcNumber(table, item);
        end = usize{item.start} + item.bits;
    }

    CHECK(!notes.HasFailed());
    CHECK(count != 0);
    CHECK(IsPadding(At(content, end)));
    return count;
}

void CheckMessageNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                       Span<const uint8> message, const NetMessageOptions& options) noexcept {
    REQUIRE(!message.IsEmpty());
    const usize bits = message.Size() * NetBitsPerByte;
    NetStateNoteReader notes(options.note, bits);
    NetStateNote item;
    if (message[0] == NetLargeRecordMessageKind) {
        REQUIRE(notes.Next(item));
        CHECK((item.kind == NetNoteKind::Record && !notes.Next(item) && !notes.HasFailed()));
        SystemAllocator allocator;
        Array<uint8> whole(allocator);
        REQUIRE((whole.TryAppend(options.note) && whole.TryAppend(options.firstNote)));
        (void)CheckStateNotes(table, names, message, whole.View(), true);
        return;
    }

    REQUIRE(message[0] == NetRpcMessageKind);
    CHECK(options.firstNote.IsEmpty());
    REQUIRE(notes.Next(item));
    CHECK((item.kind == NetNoteKind::Rpc && item.isLoose && item.isReliable && !item.isEmpty));
    CHECK((item.start == 0 && item.bits == bits && !notes.Next(item) && !notes.HasFailed()));
    // 서버의 것에는 tick이 있다. 어느 쪽의 것인지는 메시지가 말하지 않는다.
    bool isFound = false;
    for (const bool isServer : {false, true}) {
        NetBitReader reader(message);
        reader.SkipBits(NetBitsPerByte);
        const NetRpcHeader header = ReadRpcHeader(reader);
        uint32 tick = 0;
        const NetRpcItem rpc =
            ReadRpcMessage(reader, header.indexBits, MaxObjects, isServer ? &tick : nullptr);
        isFound = isFound || (!reader.HasFailed() && rpc.object == item.object &&
                              rpc.number == item.number && rpc.part == item.part);
    }

    CHECK(isFound);
    CheckRpcNumber(table, item);
}

void CheckPacketNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                      Span<const uint8> body, const NetPacketNotes& notes) noexcept {
    NetPacketNoteReader reader(notes.View());
    NetFrameReader frames(body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (frame.kind != NetFrameKind::State && frame.kind != NetFrameKind::Rpc) {
            continue;
        }

        uint32 offset = 0;
        Span<const uint8> note;
        REQUIRE(reader.Next(offset, note));
        CHECK(offset == frame.byteOffset);
        (void)(frame.kind == NetFrameKind::State
                   ? CheckStateNotes(table, names, frame.content, note)
                   : CheckRpcNotes(table, frame.content, note));
    }

    uint32 offset = 0;
    Span<const uint8> note;
    CHECK(!frames.HasFailed() && !reader.Next(offset, note) && !reader.HasFailed());
}

} // namespace rocks::net::test
