#include <NetSession/NetSchemaExchange.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <NetSession/NetSessionMessages.h>

#include "NetSessionWire.h"

namespace rocks::net {
namespace {

constexpr usize SchemaListHeaderBytes = 1 + 1 + 4; // 종류, 차례, 전체 수
constexpr usize SchemaListTypeBytes = 8 + 4;
constexpr usize SchemaDiffHeaderBytes = 1 + 3 * 4 + 2; // 종류, 종류마다의 수, 실은 수
constexpr usize SchemaDiffTypeBytes = 1 + 8 + SessionLengthBytes + 1; // 이름을 뺀 것이다
constexpr usize SchemaDiffFieldCountBytes = 2 + 2;                    // 필드의 수와 RPC의 수
constexpr usize SchemaDiffFieldBytes = SessionLengthBytes + 4;

static_assert(SchemaListHeaderBytes + NetSchemaListPartTypes * SchemaListTypeBytes <=
              NetMaxSessionMessageBytes);
static_assert(SchemaDiffHeaderBytes + NetMaxSchemaDiffNameBytes <= NetMaxSchemaDiffBytes);

uint32 SentTypeCount(usize typeCount) noexcept {
    return typeCount < NetMaxSchemaListTypes ? static_cast<uint32>(typeCount)
                                             : NetMaxSchemaListTypes;
}

// part번째 메시지에 드는 수다. part는 있는 것이어야 한다.
uint32 PartTypeCount(usize typeCount, uint32 part) noexcept {
    const uint32 rest = SentTypeCount(typeCount) - part * NetSchemaListPartTypes;
    return rest < NetSchemaListPartTypes ? rest : NetSchemaListPartTypes;
}

usize DiffTypeBytes(const NetSchemaDiffType& type) noexcept {
    return SchemaDiffTypeBytes + NetShortSchemaName(type.name).ByteCount();
}

usize DiffFieldsBytes(Span<const NetSchemaDiffField> fields) noexcept {
    usize bytes = 0;
    for (const NetSchemaDiffField& field : fields) {
        bytes += SchemaDiffFieldBytes + NetShortSchemaName(field.name).ByteCount();
    }

    return bytes;
}

void WriteDiffFields(NetBitWriter& writer, Span<const NetSchemaDiffField> fields) noexcept {
    for (const NetSchemaDiffField& field : fields) {
        WriteSessionText(writer, NetShortSchemaName(field.name));
        writer.WriteBits(field.hash, SessionNumberBits);
    }
}

uint32& DiffCount(NetSchemaDiff& diff, NetSchemaDifference difference) noexcept {
    return difference == NetSchemaDifference::ClientOnly   ? diff.clientOnly
           : difference == NetSchemaDifference::ServerOnly ? diff.serverOnly
                                                           : diff.changed;
}

Result<void> CorruptDiff() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 타입 하나의 필드와 RPC의 목록이다. 틀린 값은 reader의 실패로 남는다. 오류: OutOfMemory.
Result<void> ReadDiffFields(NetBitReader& reader, NetSchemaDiffType& type,
                            NetSchemaDiff& target) noexcept {
    type.fieldCount = static_cast<uint32>(reader.ReadBits(SessionLengthBits));
    type.rpcCount = static_cast<uint32>(reader.ReadBits(SessionLengthBits));
    type.firstField = static_cast<uint32>(target.fields.Size());
    for (uint32 index = 0; index < type.fieldCount + type.rpcCount && !reader.HasFailed();
         ++index) {
        NetSchemaDiffField field;
        field.name = ReadSessionText(reader, NetMaxSchemaNameBytes);
        field.hash = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
        if (auto added = target.fields.TryPushBack(field); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

uint32 NetSchemaListPartCount(usize typeCount) noexcept {
    const uint32 sent = SentTypeCount(typeCount);
    return sent == 0 ? 1 : (sent + NetSchemaListPartTypes - 1) / NetSchemaListPartTypes;
}

Result<usize> TryWriteSchemaListPart(Span<const NetSchemaListType> types, uint32 part,
                                     Span<uint8> buffer) noexcept {
    if (part >= NetSchemaListPartCount(types.Size())) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    NetBitWriter writer(buffer);
    writer.WriteBits(static_cast<uint8>(NetSessionMessageKind::SchemaList), SessionByteBits);
    writer.WriteBits(part, SessionByteBits);
    writer.WriteBits(types.Size(), SessionNumberBits);
    const uint32 count = PartTypeCount(types.Size(), part);
    for (const NetSchemaListType& type : types.Slice(part * NetSchemaListPartTypes, count)) {
        writer.WriteBits(type.id, SessionIdBits);
        writer.WriteBits(type.hash, SessionNumberBits);
    }

    return FinishSessionWrite(writer);
}

Result<bool> NetSchemaList::TryAdd(Span<const uint8> message) noexcept {
    const auto corrupt = []() noexcept { return Result<bool>::Failure(ErrorCode::CorruptData); };
    NetBitReader reader(message);
    const uint64 kind = reader.ReadBits(SessionByteBits);
    const uint32 part = static_cast<uint32>(reader.ReadBits(SessionByteBits));
    const uint32 typeCount = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    if (reader.HasFailed() || kind != static_cast<uint8>(NetSessionMessageKind::SchemaList) ||
        part != nextPart_ || part >= NetSchemaListPartCount(typeCount) ||
        (part != 0 && typeCount != typeCount_)) {
        return corrupt();
    }

    // 개수가 메시지의 길이와 맞는지 먼저 본다. 그래서 받은 것보다 많이 할당하지 않는다.
    const uint32 count = PartTypeCount(typeCount, part);
    if (message.Size() != SchemaListHeaderBytes + usize{count} * SchemaListTypeBytes) {
        return corrupt();
    }

    if (auto reserved = types_.TryReserve(types_.Size() + count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    uint64 last = types_.IsEmpty() ? 0 : types_[types_.Size() - 1].id;
    for (uint32 index = 0; index < count; ++index) {
        NetSchemaListType type;
        type.id = reader.ReadBits(SessionIdBits);
        type.hash = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
        // 앞 8 byte가 같은 두 타입은 있을 수 있다.
        if (type.id < last) {
            return corrupt();
        }

        last = type.id;
        if (auto added = types_.TryPushBack(type); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    typeCount_ = typeCount;
    ++nextPart_;
    return Result<bool>::Success(nextPart_ == NetSchemaListPartCount(typeCount));
}

void NetSchemaList::Clear() noexcept {
    types_ = Array<NetSchemaListType>(NetAllocator());
    typeCount_ = 0;
    nextPart_ = 0;
}

StringView NetShortSchemaName(StringView name) noexcept {
    usize count = name.ByteCount();
    if (count > NetMaxSchemaNameBytes) {
        count = NetMaxSchemaNameBytes;
        // UTF-8의 이어지는 byte 앞에서는 자르지 않는다.
        while (count > 0 && (static_cast<uint8>(name.Data()[count]) & 0xC0) == 0x80) {
            --count;
        }
    }

    const StringView cut(name.Data(), count);
    return IsNetSessionText(cut, NetMaxSchemaNameBytes) ? cut : StringView("?");
}

Result<void> TryWriteSchemaDiff(const NetSchemaDiff& diff, Array<uint8>& message) noexcept {
    usize listed = 0;
    usize nameBytes = 0;
    while (listed < diff.types.Size() && listed < NumericLimits<uint16>::Max() &&
           nameBytes + DiffTypeBytes(diff.types[listed]) <= NetMaxSchemaDiffNameBytes) {
        nameBytes += DiffTypeBytes(diff.types[listed]);
        ++listed;
    }

    if (auto sized = message.TryResize(NetMaxSchemaDiffBytes); !sized) {
        return sized;
    }

    NetBitWriter writer(Span<uint8>(message.Data(), message.Size()));
    writer.WriteBits(static_cast<uint8>(NetSessionMessageKind::SchemaDiff), SessionByteBits);
    writer.WriteBits(diff.clientOnly, SessionNumberBits);
    writer.WriteBits(diff.serverOnly, SessionNumberBits);
    writer.WriteBits(diff.changed, SessionNumberBits);
    writer.WriteBits(listed, SessionLengthBits);
    // 이름의 자리를 먼저 떼어 두어 필드가 뒤 타입의 이름을 밀어내지 못하게 한다.
    usize room = NetMaxSchemaDiffBytes - SchemaDiffHeaderBytes - nameBytes;
    for (const NetSchemaDiffType& type : diff.types.View().Slice(0, listed)) {
        const Span<const NetSchemaDiffField> fields = diff.FieldsOf(type);
        const Span<const NetSchemaDiffField> rpcs = diff.RpcsOf(type);
        const usize fieldBytes =
            SchemaDiffFieldCountBytes + DiffFieldsBytes(fields) + DiffFieldsBytes(rpcs);
        const bool withFields = type.hasFields && fieldBytes <= room;
        writer.WriteBits(static_cast<uint8>(type.difference), SessionByteBits);
        writer.WriteBits(type.id, SessionIdBits);
        WriteSessionText(writer, NetShortSchemaName(type.name));
        writer.WriteBits(withFields ? 1 : 0, SessionByteBits);
        if (!withFields) {
            continue;
        }

        room -= fieldBytes;
        writer.WriteBits(fields.Size(), SessionLengthBits);
        writer.WriteBits(rpcs.Size(), SessionLengthBits);
        WriteDiffFields(writer, fields);
        WriteDiffFields(writer, rpcs);
    }

    ROCKS_ASSERT(!writer.HasOverflowed());
    return message.TryResize(writer.ByteCount());
}

Result<void> TryReadSchemaDiff(Span<const uint8> message, NetSchemaDiff& target) noexcept {
    NetBitReader reader(message);
    const uint64 kind = reader.ReadBits(SessionByteBits);
    target.clientOnly = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.serverOnly = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.changed = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    const uint32 listed = static_cast<uint32>(reader.ReadBits(SessionLengthBits));
    if (reader.HasFailed() || kind != static_cast<uint8>(NetSessionMessageKind::SchemaDiff) ||
        message.Size() > NetMaxSchemaDiffBytes) {
        return CorruptDiff();
    }

    NetSchemaDiff seen; // 실은 것이 전체 수보다 많으면 안 된다
    for (uint32 index = 0; index < listed && !reader.HasFailed(); ++index) {
        NetSchemaDiffType type;
        const uint64 difference = reader.ReadBits(SessionByteBits);
        type.id = reader.ReadBits(SessionIdBits);
        type.name = ReadSessionText(reader, NetMaxSchemaNameBytes);
        const uint64 hasFields = reader.ReadBits(SessionByteBits);
        if (reader.HasFailed() ||
            difference < static_cast<uint8>(NetSchemaDifference::ClientOnly) ||
            difference > static_cast<uint8>(NetSchemaDifference::Changed) || hasFields > 1) {
            return CorruptDiff();
        }

        type.difference = static_cast<NetSchemaDifference>(difference);
        type.hasFields = hasFields == 1;
        if (++DiffCount(seen, type.difference) > DiffCount(target, type.difference)) {
            return CorruptDiff();
        }

        if (type.hasFields) {
            if (auto read = ReadDiffFields(reader, type, target); !read) {
                return read;
            }
        }

        if (auto added = target.types.TryPushBack(type); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return IsSessionReadComplete(reader) ? Result<void>::Success() : CorruptDiff();
}

} // namespace rocks::net
