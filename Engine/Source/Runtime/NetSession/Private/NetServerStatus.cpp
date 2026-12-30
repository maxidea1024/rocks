#include <NetSession/NetServerStatus.h>

#include <Platform/Memory.h>

#include "NetSessionWire.h"

namespace rocks::net {
namespace {

// 종류 1, 형식 번호 1, 난수 8이다.
constexpr usize StatusHeaderBytes = 10;
constexpr usize StatusKeyIdBytes = 16;
// 프로토콜 번호, 인원, 정원 4씩, instance 8, tick rate 2, 비밀번호와 속성 수 1씩이다.
constexpr usize StatusNumberBytes = 24;
constexpr uint32 StatusNonceBits = 64;

// 가장 긴 값으로 채운 응답도 datagram 하나에 든다.
static_assert(StatusHeaderBytes + StatusNumberBytes + 2 * NetSessionHashBytes + StatusKeyIdBytes +
                  crypto::ChannelKeyBytes + 3 * SessionLengthBytes + NetMaxServerNameBytes +
                  NetMaxWorldNameBytes + NetMaxBuildIdBytes +
                  NetMaxSessionOptions * 2 * SessionLengthBytes + NetMaxServerAttributesBytes <=
              NetMaxDatagramBytes);

void WriteHeader(NetBitWriter& writer, uint8 kind, uint64 nonce) noexcept {
    writer.WriteBits(kind, SessionByteBits);
    writer.WriteBits(NetStatusFormatVersion, SessionByteBits);
    writer.WriteBits(nonce, StatusNonceBits);
}

uint64 ReadHeader(NetBitReader& reader, uint8 kind) noexcept {
    const bool matches = reader.ReadBits(SessionByteBits) == kind &&
                         reader.ReadBits(SessionByteBits) == NetStatusFormatVersion;
    if (!matches) {
        reader.MarkFailed();
    }

    return reader.ReadBits(StatusNonceBits);
}

} // namespace

Result<usize> TryWriteStatusQuery(uint64 nonce, Span<uint8> buffer) noexcept {
    if (buffer.Size() < NetStatusQueryBytes) {
        return Result<usize>::Failure(ErrorCode::CapacityExceeded);
    }

    platform::MemoryZero(buffer.Data(), NetStatusQueryBytes);
    NetBitWriter writer(buffer);
    WriteHeader(writer, NetStatusQueryKind, nonce);
    return Result<usize>::Success(NetStatusQueryBytes);
}

bool ReadStatusQuery(Span<const uint8> datagram, uint64& nonce) noexcept {
    if (datagram.Size() != NetStatusQueryBytes) {
        return false;
    }

    NetBitReader reader(datagram);
    nonce = ReadHeader(reader, NetStatusQueryKind);
    return !reader.HasFailed();
}

Result<usize> TryWriteStatusReply(uint64 nonce, const NetServerStatus& status,
                                  Span<uint8> buffer) noexcept {
    if (!IsNetSessionText(status.name, NetMaxServerNameBytes) ||
        !IsNetSessionText(status.worldName, NetMaxWorldNameBytes) ||
        !IsNetSessionText(status.buildId, NetMaxBuildIdBytes) ||
        status.attributes.ByteCount() > NetMaxServerAttributesBytes) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    NetBitWriter writer(buffer);
    WriteHeader(writer, NetStatusReplyKind, nonce);
    writer.WriteBits(status.instance, StatusNonceBits);
    writer.WriteBits(status.protocolVersion, SessionNumberBits);
    writer.WriteBytes(Span<const uint8>(status.schemaHash.bytes));
    writer.WriteBytes(Span<const uint8>(status.contentHash.bytes));
    writer.WriteBits(status.publicKey.id.value.high, StatusNonceBits);
    writer.WriteBits(status.publicKey.id.value.low, StatusNonceBits);
    writer.WriteBytes(status.publicKey.View());
    writer.WriteBits(status.tickRate, SessionLengthBits);
    writer.WriteBits(status.players, SessionNumberBits);
    writer.WriteBits(status.maxPlayers, SessionNumberBits);
    writer.WriteBits(status.requiresPassword ? 1 : 0, SessionByteBits);
    WriteSessionText(writer, status.name);
    WriteSessionText(writer, status.worldName);
    WriteSessionText(writer, status.buildId);
    WriteSessionOptions(writer, status.attributes);
    return FinishSessionWrite(writer);
}

bool ReadStatusReply(Span<const uint8> datagram, uint64& nonce, NetServerStatus& status) noexcept {
    NetBitReader reader(datagram);
    nonce = ReadHeader(reader, NetStatusReplyKind);
    status.instance = reader.ReadBits(StatusNonceBits);
    status.protocolVersion = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    reader.ReadBytes(Span<uint8>(status.schemaHash.bytes));
    reader.ReadBytes(Span<uint8>(status.contentHash.bytes));
    status.publicKey.id.value.high = reader.ReadBits(StatusNonceBits);
    status.publicKey.id.value.low = reader.ReadBits(StatusNonceBits);
    reader.ReadBytes(Span<uint8>(status.publicKey.bytes));
    status.tickRate = static_cast<uint16>(reader.ReadBits(SessionLengthBits));
    status.players = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    status.maxPlayers = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    const uint64 password = reader.ReadBits(SessionByteBits);
    status.requiresPassword = password == 1;
    status.name = ReadSessionText(reader, NetMaxServerNameBytes);
    status.worldName = ReadSessionText(reader, NetMaxWorldNameBytes);
    status.buildId = ReadSessionText(reader, NetMaxBuildIdBytes);
    return ReadSessionOptions(reader, status.attributes) && IsSessionReadComplete(reader) &&
           password <= 1 && status.attributes.ByteCount() <= NetMaxServerAttributesBytes;
}

} // namespace rocks::net
