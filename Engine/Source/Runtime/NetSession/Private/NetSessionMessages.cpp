#include <NetSession/NetSessionMessages.h>

#include <Base/Compiler.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>

namespace rocks::net {
namespace {

constexpr uint32 ByteBits = 8;
constexpr uint32 LengthBits = 16;
constexpr uint32 NumberBits = 32;
constexpr usize LengthBytes = 2;

// 가장 긴 접속 요청도 참가 전 상한 안에 든다. 앞의 상수는 종류, 옵션 수, rate, 플랫폼이다.
static_assert(7 + LengthBytes + NetMaxBuildIdBytes + LengthBytes + NetMaxPlayerNameBytes +
                  2 * NetSessionHashBytes + LengthBytes + NetMaxJoinTokenBytes + LengthBytes +
                  NetResumeTokenBytes + NetMaxJoinOptions * 2 * LengthBytes +
                  NetMaxJoinOptionsBytes <=
              NetMaxSessionMessageBytes);

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

void WriteKind(NetBitWriter& writer, NetSessionMessageKind kind) noexcept {
    writer.WriteBits(static_cast<uint8>(kind), ByteBits);
}

void WriteBlock(NetBitWriter& writer, Span<const uint8> bytes) noexcept {
    writer.WriteBits(bytes.Size(), LengthBits);
    writer.WriteBytes(bytes);
}

void WriteText(NetBitWriter& writer, StringView text) noexcept {
    WriteBlock(writer, BytesOf(text));
}

Result<usize> Finish(const NetBitWriter& writer) noexcept {
    return writer.HasOverflowed() ? Result<usize>::Failure(ErrorCode::CapacityExceeded)
                                  : Result<usize>::Success(writer.ByteCount());
}

Result<usize> Invalid() noexcept {
    return Result<usize>::Failure(ErrorCode::InvalidArgument);
}

Span<const uint8> ReadBlock(NetBitReader& reader, usize maxBytes) noexcept {
    const usize count = reader.ReadBits(LengthBits);
    if (count > maxBytes) {
        reader.MarkFailed();
        return {};
    }

    return reader.TakeBytes(count);
}

StringView ReadText(NetBitReader& reader, usize maxBytes) noexcept {
    const Span<const uint8> bytes = ReadBlock(reader, maxBytes);
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!IsNetSessionText(text, maxBytes)) {
        reader.MarkFailed();
        return {};
    }

    return text;
}

// 종류가 맞는지 보고 그 뒤부터 읽게 한다.
NetBitReader Begin(Span<const uint8> message, NetSessionMessageKind kind) noexcept {
    NetBitReader reader(message);
    if (reader.ReadBits(ByteBits) != static_cast<uint8>(kind)) {
        reader.MarkFailed();
    }

    return reader;
}

bool IsComplete(const NetBitReader& reader) noexcept {
    return !reader.HasFailed() && reader.RemainingBits() == 0;
}

bool IsWorldMessage(NetSessionMessageKind kind) noexcept {
    return kind == NetSessionMessageKind::WorldReady || kind == NetSessionMessageKind::PlayerStart;
}

} // namespace

const char* NetPlatformName(NetPlatform platform) noexcept {
    static constexpr const char* Names[NetPlatformCount] = {"unknown", "windows", "linux",
                                                            "mac",     "android", "ios"};
    const uint8 index = static_cast<uint8>(platform);
    return index < NetPlatformCount ? Names[index] : Names[0];
}

NetPlatform NetLocalPlatform() noexcept {
#if ROCKS_PLATFORM_WINDOWS
    return NetPlatform::Windows;
#elif ROCKS_PLATFORM_ANDROID
    return NetPlatform::Android;
#elif ROCKS_PLATFORM_IOS
    return NetPlatform::Ios;
#elif ROCKS_PLATFORM_MAC
    return NetPlatform::Mac;
#else
    return NetPlatform::Linux;
#endif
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

Result<void> NetJoinOptions::TryAdd(StringView key, StringView value) noexcept {
    if (key.IsEmpty() || !IsNetSessionText(key, NetMaxJoinOptionKeyBytes) ||
        !IsNetSessionText(value, NetMaxJoinOptionValueBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const NetJoinOption& option : View()) {
        if (option.key == key) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize bytes = bytes_ + key.ByteCount() + value.ByteCount();
    if (count_ == NetMaxJoinOptions || bytes > NetMaxJoinOptionsBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    options_[count_] = {key, value};
    ++count_;
    bytes_ = bytes;
    return Result<void>::Success();
}

StringView NetJoinOptions::Find(StringView key) const noexcept {
    for (const NetJoinOption& option : View()) {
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
    WriteText(writer, message.buildId);
    WriteText(writer, message.playerName);
    writer.WriteBytes(Span<const uint8>(message.schemaHash.bytes));
    writer.WriteBytes(Span<const uint8>(message.contentHash.bytes));
    WriteBlock(writer, message.token);
    WriteBlock(writer, message.resumeToken);
    writer.WriteBits(message.options.View().Size(), ByteBits);
    for (const NetJoinOption& option : message.options.View()) {
        WriteText(writer, option.key);
        WriteText(writer, option.value);
    }

    writer.WriteBits(message.rate, NumberBits);
    writer.WriteBits(static_cast<uint8>(message.platform), ByteBits);
    return Finish(writer);
}

Result<usize> TryWriteJoinRejected(const NetJoinRejected& message, Span<uint8> buffer) noexcept {
    const uint8 reason = static_cast<uint8>(message.reason);
    if (reason == 0 || reason >= NetCloseReasonCount ||
        !IsNetSessionText(message.text, NetMaxRejectTextBytes) ||
        !IsNetSessionText(message.detail, NetMaxRejectDetailBytes)) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::JoinRejected);
    writer.WriteBits(reason, ByteBits);
    WriteText(writer, message.text);
    WriteText(writer, message.detail);
    return Finish(writer);
}

Result<usize> TryWriteJoinAccepted(const NetJoinAccepted& message, Span<uint8> buffer) noexcept {
    if (message.playerId == 0 || message.tickRate == 0 || message.sendInterval == 0 ||
        message.resumeToken.Size() != NetResumeTokenBytes ||
        !IsNetSessionText(message.worldName, NetMaxWorldNameBytes) ||
        !IsNetSessionText(message.worldOptions, NetMaxWorldOptionsBytes)) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, NetSessionMessageKind::JoinAccepted);
    writer.WriteBits(message.playerId, NumberBits);
    writer.WriteBits(message.tickRate, LengthBits);
    writer.WriteBits(message.serverTick, NumberBits);
    writer.WriteBits(message.sendInterval, ByteBits);
    writer.WriteBits(message.rate, NumberBits);
    writer.WriteBits(message.worldNumber, NumberBits);
    WriteText(writer, message.worldName);
    WriteText(writer, message.worldOptions);
    writer.WriteBytes(message.resumeToken);
    writer.WriteBits(message.resumed ? 1 : 0, ByteBits);
    return Finish(writer);
}

Result<usize> TryWriteWorldMessage(NetSessionMessageKind kind, uint32 worldNumber,
                                   Span<uint8> buffer) noexcept {
    if (!IsWorldMessage(kind)) {
        return Invalid();
    }

    NetBitWriter writer(buffer);
    WriteKind(writer, kind);
    writer.WriteBits(worldNumber, NumberBits);
    return Finish(writer);
}

bool ReadJoinRequest(Span<const uint8> message, NetJoinRequest& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinRequest);
    target.buildId = ReadText(reader, NetMaxBuildIdBytes);
    target.playerName = ReadText(reader, NetMaxPlayerNameBytes);
    reader.ReadBytes(Span<uint8>(target.schemaHash.bytes));
    reader.ReadBytes(Span<uint8>(target.contentHash.bytes));
    target.token = ReadBlock(reader, NetMaxJoinTokenBytes);
    target.resumeToken = ReadBlock(reader, NetResumeTokenBytes);
    if (!target.resumeToken.IsEmpty() && target.resumeToken.Size() != NetResumeTokenBytes) {
        return false;
    }

    target.options = NetJoinOptions();
    const uint64 count = reader.ReadBits(ByteBits);
    for (uint64 index = 0; index < count && !reader.HasFailed(); ++index) {
        const StringView key = ReadText(reader, NetMaxJoinOptionKeyBytes);
        const StringView value = ReadText(reader, NetMaxJoinOptionValueBytes);
        if (!target.options.TryAdd(key, value)) {
            return false;
        }
    }

    target.rate = static_cast<uint32>(reader.ReadBits(NumberBits));
    const uint64 platform = reader.ReadBits(ByteBits);
    if (platform >= NetPlatformCount) {
        return false;
    }

    target.platform = static_cast<NetPlatform>(platform);
    return IsComplete(reader);
}

bool ReadJoinRejected(Span<const uint8> message, NetJoinRejected& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinRejected);
    const uint64 reason = reader.ReadBits(ByteBits);
    if (reason == 0 || reason >= NetCloseReasonCount) {
        return false;
    }

    target.reason = static_cast<NetCloseReason>(reason);
    target.text = ReadText(reader, NetMaxRejectTextBytes);
    target.detail = ReadText(reader, NetMaxRejectDetailBytes);
    return IsComplete(reader);
}

bool ReadJoinAccepted(Span<const uint8> message, NetJoinAccepted& target) noexcept {
    NetBitReader reader = Begin(message, NetSessionMessageKind::JoinAccepted);
    target.playerId = static_cast<uint32>(reader.ReadBits(NumberBits));
    target.tickRate = static_cast<uint16>(reader.ReadBits(LengthBits));
    target.serverTick = static_cast<uint32>(reader.ReadBits(NumberBits));
    target.sendInterval = static_cast<uint8>(reader.ReadBits(ByteBits));
    target.rate = static_cast<uint32>(reader.ReadBits(NumberBits));
    target.worldNumber = static_cast<uint32>(reader.ReadBits(NumberBits));
    target.worldName = ReadText(reader, NetMaxWorldNameBytes);
    target.worldOptions = ReadText(reader, NetMaxWorldOptionsBytes);
    target.resumeToken = reader.TakeBytes(NetResumeTokenBytes);
    const uint64 resumed = reader.ReadBits(ByteBits);
    target.resumed = resumed == 1;
    return IsComplete(reader) && target.playerId != 0 && target.tickRate != 0 &&
           target.sendInterval != 0 && resumed <= 1;
}

bool ReadWorldMessage(NetSessionMessageKind kind, Span<const uint8> message,
                      uint32& worldNumber) noexcept {
    NetBitReader reader = Begin(message, kind);
    worldNumber = static_cast<uint32>(reader.ReadBits(NumberBits));
    return IsWorldMessage(kind) && IsComplete(reader);
}

} // namespace rocks::net
