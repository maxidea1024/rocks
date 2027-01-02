#include <NetSession/NetSessionMessages.h>

#include <Base/Compiler.h>

#include "NetSessionWire.h"

namespace rocks::net {
namespace {

// 가장 긴 접속 요청도 참가 전 상한 안에 든다. 앞의 상수는 종류, 콘텐츠 요약, 옵션 수, rate,
// 플랫폼이다.
static_assert(19 + SessionLengthBytes + NetMaxBuildIdBytes + SessionLengthBytes +
                  NetMaxPlayerNameBytes + 2 * NetSessionHashBytes + SessionLengthBytes +
                  NetMaxJoinTokenBytes + SessionLengthBytes + NetResumeTokenBytes +
                  NetMaxSessionOptions * 2 * SessionLengthBytes + NetMaxSessionOptionsBytes <=
              NetMaxSessionMessageBytes);

void WriteKind(NetBitWriter& writer, NetSessionMessageKind kind) noexcept {
    writer.WriteBits(static_cast<uint8>(kind), SessionByteBits);
}

Result<usize> Invalid() noexcept {
    return Result<usize>::Failure(ErrorCode::InvalidArgument);
}

// 종류가 맞는지 보고 그 뒤부터 읽게 한다.
NetBitReader Begin(Span<const uint8> message, NetSessionMessageKind kind) noexcept {
    NetBitReader reader(message);
    if (reader.ReadBits(SessionByteBits) != static_cast<uint8>(kind)) {
        reader.MarkFailed();
    }

    return reader;
}

} // namespace

bool IsNetSecretMessageKind(uint8 kind) noexcept {
    // default를 두지 않는다. 새 종류를 더하면 여기에 적을 때까지 컴파일되지 않는다.
    switch (static_cast<NetSessionMessageKind>(kind)) {
    case NetSessionMessageKind::JoinRequest:  // 접속 토큰, 재개 토큰
    case NetSessionMessageKind::JoinAccepted: // 재개 토큰
        return true;
    case NetSessionMessageKind::JoinRejected:
    case NetSessionMessageKind::WorldReady:
    case NetSessionMessageKind::PlayerStart:
    case NetSessionMessageKind::TravelBegin:
    case NetSessionMessageKind::TravelReady:
    case NetSessionMessageKind::SchemaList:
    case NetSessionMessageKind::SchemaDiff:
        return false;
    }

    return false;
}

const char* NetPlatformName(NetPlatform platform) noexcept {
    static constexpr const char* Names[NetPlatformCount] = {"unknown", "windows", "linux",
                                                            "mac",     "android", "ios"};
    const uint8 index = static_cast<uint8>(platform);
    return index < NetPlatformCount ? Names[index] : Names[0];
}

NetPlatform NetLocalPlatform() noexcept {
    if constexpr (IsWindows) {
        return NetPlatform::Windows;
    } else if constexpr (IsAndroid) {
        return NetPlatform::Android;
    } else if constexpr (IsIOS) {
        return NetPlatform::Ios;
    } else if constexpr (IsMac) {
        return NetPlatform::Mac;
    } else {
        return NetPlatform::Linux;
    }
}

bool IsNetSessionText(StringView text, usize maxBytes) noexcept {
    if (text.ByteCount() > maxBytes || !text.IsValidUtf8()) {
        return false;
    }

    for (const char character : text) {
        const uint8 value = static_cast<uint8>(character);
        if (value < 0x20 || value == 0x7F) {
            return false;
        }
    }

    return true;
}

Result<void> NetSessionOptions::TryAdd(StringView key, StringView value) noexcept {
    if (key.IsEmpty() || !IsNetSessionText(key, NetMaxSessionOptionKeyBytes) ||
        !IsNetSessionText(value, NetMaxSessionOptionValueBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const NetSessionOption& option : View()) {
        if (option.key == key) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize bytes = bytes_ + key.ByteCount() + value.ByteCount();
    if (count_ == NetMaxSessionOptions || bytes > NetMaxSessionOptionsBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    options_[count_] = {key, value};
    ++count_;
    bytes_ = bytes;
    return Result<void>::Success();
}

StringView NetSessionOptions::Find(StringView key) const noexcept {
    for (const NetSessionOption& option : View()) {
        if (option.key == key) {
            return option.value;
        }
    }

    return {};
}

Result<usize> TryWriteJoinRequest(const NetJoinRequest& message, Span<uint8> buffer) noexcept {
    const usize resumeBytes = message.resumeToken.Size();
    if (!IsNetSessionText(message.buildId, NetMaxBuildIdBytes) ||
        !IsNetSessionText(message.playerName, NetMaxPlayerNameBytes) ||
        message.token.Size() > NetMaxJoinTokenBytes ||
        (resumeBytes != 0 && resumeBytes != NetResumeTokenBytes) ||
        static_cast<uint8>(message.platform) >= NetPlatformCount) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::JoinRequest);
    WriteSessionText(writer, message.buildId);
    WriteSessionText(writer, message.playerName);
    writer.WriteBytes(Span<const uint8>(message.schemaHash.bytes));
    writer.WriteBytes(Span<const uint8>(message.contentHash.bytes));
    writer.WriteBits(message.content.assetCount, SessionNumberBits);
    writer.WriteBits(message.content.assetsHash, SessionIdBits);
    WriteSessionBlock(writer, message.token);
    WriteSessionBlock(writer, message.resumeToken);
    WriteSessionOptions(writer, message.options);
    writer.WriteBits(message.rate, SessionNumberBits);
    writer.WriteBits(static_cast<uint8>(message.platform), SessionByteBits);
    return FinishSessionWrite(writer);
}

Result<usize> TryWriteJoinRejected(const NetJoinRejected& message, Span<uint8> buffer) noexcept {
    const uint8 reason = static_cast<uint8>(message.reason);
    if (reason == 0 || reason >= NetCloseReasonCount ||
        (message.asksForTypes && message.reason != NetCloseReason::SchemaMismatch) ||
        !IsNetSessionText(message.text, NetMaxRejectTextBytes) ||
        !IsNetSessionText(message.detail, NetMaxRejectDetailBytes)) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::JoinRejected);
    writer.WriteBits(reason, SessionByteBits);
    WriteSessionText(writer, message.text);
    WriteSessionText(writer, message.detail);
    writer.WriteBits(message.asksForTypes ? 1 : 0, SessionByteBits);
    return FinishSessionWrite(writer);
}

Result<usize> TryWriteJoinAccepted(const NetJoinAccepted& message, Span<uint8> buffer) noexcept {
    if (message.playerId == 0 || message.tickRate == 0 || message.sendInterval == 0 ||
        (message.stateChecks & ~NetStateCheckMask) != 0 ||
        message.resumeToken.Size() != NetResumeTokenBytes ||
        !IsNetSessionText(message.worldName, NetMaxWorldNameBytes) ||
        !IsNetSessionText(message.worldOptions, NetMaxWorldOptionsBytes)) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::JoinAccepted);
    writer.WriteBits(message.playerId, SessionNumberBits);
    writer.WriteBits(message.tickRate, SessionLengthBits);
    writer.WriteBits(message.serverTick, SessionNumberBits);
    writer.WriteBits(message.sendInterval, SessionByteBits);
    writer.WriteBits(message.stateChecks, SessionByteBits);
    writer.WriteBits(message.rate, SessionNumberBits);
    writer.WriteBits(message.worldNumber, SessionNumberBits);
    WriteSessionText(writer, message.worldName);
    WriteSessionText(writer, message.worldOptions);
    writer.WriteBytes(message.resumeToken);
    writer.WriteBits(message.resumed ? 1 : 0, SessionByteBits);
    return FinishSessionWrite(writer);
}

Result<usize> TryWriteWorldReady(uint32 worldNumber, Span<uint8> buffer) noexcept {
    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::WorldReady);
    writer.WriteBits(worldNumber, SessionNumberBits);
    return FinishSessionWrite(writer);
}

Result<usize> TryWritePlayerStart(const NetPlayerStart& message, Span<uint8> buffer) noexcept {
    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::PlayerStart);
    writer.WriteBits(message.worldNumber, SessionNumberBits);
    writer.WriteBits(message.hasPlayerState ? 1 : 0, SessionByteBits);
    return FinishSessionWrite(writer);
}

bool ReadJoinRequest(Span<const uint8> message, NetJoinRequest& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinRequest);
    target.buildId = ReadSessionText(reader, NetMaxBuildIdBytes);
    target.playerName = ReadSessionText(reader, NetMaxPlayerNameBytes);
    reader.ReadBytes(Span<uint8>(target.schemaHash.bytes));
    reader.ReadBytes(Span<uint8>(target.contentHash.bytes));
    target.content.assetCount = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.content.assetsHash = reader.ReadBits(SessionIdBits);
    target.token = ReadSessionBlock(reader, NetMaxJoinTokenBytes);
    target.resumeToken = ReadSessionBlock(reader, NetResumeTokenBytes);
    if (!target.resumeToken.IsEmpty() && target.resumeToken.Size() != NetResumeTokenBytes) {
        return false;
    }

    if (!ReadSessionOptions(reader, target.options)) {
        return false;
    }

    target.rate = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    const uint64 platform = reader.ReadBits(SessionByteBits);
    if (platform >= NetPlatformCount) {
        return false;
    }

    target.platform = static_cast<NetPlatform>(platform);
    return IsSessionReadComplete(reader);
}

bool ReadJoinRejected(Span<const uint8> message, NetJoinRejected& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinRejected);
    const uint64 reason = reader.ReadBits(SessionByteBits);
    if (reason == 0 || reason >= NetCloseReasonCount) {
        return false;
    }

    target.reason = static_cast<NetCloseReason>(reason);
    target.text = ReadSessionText(reader, NetMaxRejectTextBytes);
    target.detail = ReadSessionText(reader, NetMaxRejectDetailBytes);
    const uint64 asksForTypes = reader.ReadBits(SessionByteBits);
    target.asksForTypes = asksForTypes == 1;
    return IsSessionReadComplete(reader) && asksForTypes <= 1 &&
           (asksForTypes == 0 || target.reason == NetCloseReason::SchemaMismatch);
}

bool ReadJoinAccepted(Span<const uint8> message, NetJoinAccepted& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinAccepted);
    target.playerId = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.tickRate = static_cast<uint16>(reader.ReadBits(SessionLengthBits));
    target.serverTick = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.sendInterval = static_cast<uint8>(reader.ReadBits(SessionByteBits));
    target.stateChecks = static_cast<uint8>(reader.ReadBits(SessionByteBits));
    target.rate = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.worldNumber = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    target.worldName = ReadSessionText(reader, NetMaxWorldNameBytes);
    target.worldOptions = ReadSessionText(reader, NetMaxWorldOptionsBytes);
    target.resumeToken = reader.TakeBytes(NetResumeTokenBytes);
    const uint64 resumed = reader.ReadBits(SessionByteBits);
    target.resumed = resumed == 1;
    return IsSessionReadComplete(reader) && target.playerId != 0 && target.tickRate != 0 &&
           target.sendInterval != 0 && (target.stateChecks & ~NetStateCheckMask) == 0 &&
           resumed <= 1;
}

bool ReadWorldReady(Span<const uint8> message, uint32& worldNumber) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::WorldReady);
    worldNumber = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    return IsSessionReadComplete(reader);
}

bool ReadPlayerStart(Span<const uint8> message, NetPlayerStart& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::PlayerStart);
    target.worldNumber = static_cast<uint32>(reader.ReadBits(SessionNumberBits));
    const uint64 hasPlayerState = reader.ReadBits(SessionByteBits);
    target.hasPlayerState = hasPlayerState == 1;
    return IsSessionReadComplete(reader) && hasPlayerState <= 1;
}

} // namespace rocks::net
