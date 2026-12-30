#pragma once

#include <Core/Result.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetSession/NetSessionMessages.h>

// 접속 메시지와 상태 질의가 함께 쓰는 칸 형식이다. 글과 byte 묶음은 길이 16 bit와 내용이다.
namespace rocks::net {

inline constexpr uint32 SessionByteBits = 8;
inline constexpr uint32 SessionLengthBits = 16;
inline constexpr uint32 SessionNumberBits = 32;
inline constexpr uint32 SessionIdBits = 64;
inline constexpr usize SessionLengthBytes = 2;

inline Span<const uint8> SessionTextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

inline void WriteSessionBlock(NetBitWriter& writer, Span<const uint8> bytes) noexcept {
    writer.WriteBits(bytes.Size(), SessionLengthBits);
    writer.WriteBytes(bytes);
}

inline void WriteSessionText(NetBitWriter& writer, StringView text) noexcept {
    WriteSessionBlock(writer, SessionTextBytes(text));
}

inline Result<usize> FinishSessionWrite(const NetBitWriter& writer) noexcept {
    return writer.HasOverflowed() ? Result<usize>::Failure(ErrorCode::CapacityExceeded)
                                  : Result<usize>::Success(writer.ByteCount());
}

inline Span<const uint8> ReadSessionBlock(NetBitReader& reader, usize maxBytes) noexcept {
    const usize count = reader.ReadBits(SessionLengthBits);
    if (count > maxBytes) {
        reader.MarkFailed();
        return {};
    }

    return reader.TakeBytes(count);
}

inline StringView ReadSessionText(NetBitReader& reader, usize maxBytes) noexcept {
    const Span<const uint8> bytes = ReadSessionBlock(reader, maxBytes);
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!IsNetSessionText(text, maxBytes)) {
        reader.MarkFailed();
        return {};
    }

    return text;
}

inline void WriteSessionOptions(NetBitWriter& writer, const NetSessionOptions& options) noexcept {
    writer.WriteBits(options.View().Size(), SessionByteBits);
    for (const NetSessionOption& option : options.View()) {
        WriteSessionText(writer, option.key);
        WriteSessionText(writer, option.value);
    }
}

// 규칙에 어긋나면 거짓이다.
inline bool ReadSessionOptions(NetBitReader& reader, NetSessionOptions& options) noexcept {
    options = NetSessionOptions();
    const uint64 count = reader.ReadBits(SessionByteBits);
    for (uint64 index = 0; index < count && !reader.HasFailed(); ++index) {
        const StringView key = ReadSessionText(reader, NetMaxSessionOptionKeyBytes);
        const StringView value = ReadSessionText(reader, NetMaxSessionOptionValueBytes);
        if (!options.TryAdd(key, value)) {
            return false;
        }
    }

    return !reader.HasFailed();
}

inline bool IsSessionReadComplete(const NetBitReader& reader) noexcept {
    return !reader.HasFailed() && reader.RemainingBits() == 0;
}

} // namespace rocks::net
