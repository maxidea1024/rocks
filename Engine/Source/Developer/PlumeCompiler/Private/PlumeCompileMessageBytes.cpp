#include <PlumeCompiler/PlumeCompileMessageBytes.h>

#include "PlumeCompilerLog.h"
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// 문자열 정렬이다(결과 형식 공통 꼴 — 06.12.11 PU4e3).
constexpr usize MessageBytesTextAlignment = 4;
// 아는 가장 큰 severity 값이다.
constexpr uint32 MessageBytesMaxSeverity = static_cast<uint32>(PlumeCompileSeverity::Error);
// 아는 가장 큰 role 값이다.
constexpr uint32 MessageBytesMaxRole = static_cast<uint32>(PlumeScriptRole::SystemUpdate);
// callPath Guid 하나의 byte 수다(high·low uint64).
constexpr usize MessageBytesGuidBytes = 16;

void MessageBytesPad(ByteWriter& writer) noexcept {
    const usize rest = writer.Size() % MessageBytesTextAlignment;
    writer.WriteZeros(rest == 0 ? 0 : MessageBytesTextAlignment - rest);
}

void MessageBytesWriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    MessageBytesPad(writer);
}

// 메시지 byte를 읽는 cursor다. 첫 실패 원인을 남긴다.
struct MessageBytesCursor {
    explicit MessageBytesCursor(Span<const uint8> bytes) noexcept : reader(bytes) {
    }

    bool Fail(const char* why) noexcept {
        if (cause == nullptr) {
            cause = why;
        }

        reader.MarkFailed();
        return false;
    }

    bool U32(uint32& value) noexcept {
        value = reader.ReadU32LE();
        return !reader.Failed() || Fail("a value runs past the bytes");
    }

    bool U64(uint64& value) noexcept {
        value = reader.ReadU64LE();
        return !reader.Failed() || Fail("a value runs past the bytes");
    }

    bool Text(StringView& out) noexcept {
        uint32 length = 0;
        if (!U32(length)) {
            return false;
        }

        if (!reader.CanRead(length)) {
            return Fail("a length runs past the bytes");
        }

        const Span<const uint8> bytes = reader.Take(length);
        const usize rest = reader.Position() % MessageBytesTextAlignment;
        if (rest != 0) {
            const Span<const uint8> padding = reader.Take(MessageBytesTextAlignment - rest);
            if (reader.Failed()) {
                return Fail("padding runs past the bytes");
            }

            for (const uint8 value : padding) {
                if (value != 0) {
                    return Fail("a padding byte is not zero");
                }
            }
        }

        out = StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        return static_cast<bool>(out.ValidateUtf8()) || Fail("text is not UTF-8");
    }

    ByteReader reader;
    const char* cause = nullptr;
};

Result<void> MessageBytesCorrupt(const char* cause) noexcept {
    Log::Error(LogPlumeCompiler, "Plume compile messages are corrupt: {Cause}", cause);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> WritePlumeCompileMessages(Span<const PlumeCompileMessage> messages, NamePool& names,
                                       Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    writer.WriteU32LE(PlumeCompileMessagesVersion);
    writer.WriteU32LE(static_cast<uint32>(messages.Size()));
    for (const PlumeCompileMessage& message : messages) {
        writer.WriteU32LE(static_cast<uint32>(message.severity));
        writer.WriteU32LE(static_cast<uint32>(message.code));
        MessageBytesWriteText(writer, message.subject.View());
        writer.WriteU64LE(message.node.high);
        writer.WriteU64LE(message.node.low);
        if (message.pin.IsNone()) {
            MessageBytesWriteText(writer, StringView());
        } else {
            auto lease = names.Acquire(message.pin);
            if (!lease) {
                if (lease.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                Log::Error(LogPlumeCompiler,
                           "Plume compile messages were not written: a pin name is not in the "
                           "name pool ({Error})",
                           ErrorCodeName(lease.Error()));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            MessageBytesWriteText(writer, lease.Value().View());
        }

        writer.WriteU32LE(message.line);
        writer.WriteU32LE(message.column);
        writer.WriteU64LE(message.emitter.high);
        writer.WriteU64LE(message.emitter.low);
        writer.WriteU32LE(static_cast<uint32>(message.role));
        writer.WriteU32LE(static_cast<uint32>(message.callPath.Size()));
        for (const Guid& opener : message.callPath) {
            writer.WriteU64LE(opener.high);
            writer.WriteU64LE(opener.low);
        }

        MessageBytesWriteText(writer, message.detail.View());
        MessageBytesWriteText(writer, message.suggestion.View());
    }

    return writer.Status();
}

Result<void> ReadPlumeCompileMessages(Span<const uint8> bytes, NamePool& names,
                                      Array<PlumeCompileMessage>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<PlumeCompileMessage> read(allocator);
    // pin 글은 모든 검사를 마친 뒤 pool에 넣는다(손상 byte의 글이 pool에 쌓이지 않게).
    Array<StringView> pins(allocator);
    MessageBytesCursor cursor(bytes);
    uint32 version = 0;
    uint32 count = 0;
    if (!cursor.U32(version) || !cursor.U32(count)) {
        return MessageBytesCorrupt(cursor.cause);
    }

    if (version != PlumeCompileMessagesVersion) {
        return MessageBytesCorrupt("the version is not the current one");
    }

    for (uint32 index = 0; index < count; ++index) {
        uint32 severity = 0;
        uint32 code = 0;
        StringView subject;
        uint64 high = 0;
        uint64 low = 0;
        StringView pin;
        uint32 line = 0;
        uint32 column = 0;
        uint64 emitterHigh = 0;
        uint64 emitterLow = 0;
        uint32 role = 0;
        uint32 pathCount = 0;
        if (!cursor.U32(severity) || !cursor.U32(code) || !cursor.Text(subject) ||
            !cursor.U64(high) || !cursor.U64(low) || !cursor.Text(pin) || !cursor.U32(line) ||
            !cursor.U32(column) || !cursor.U64(emitterHigh) || !cursor.U64(emitterLow) ||
            !cursor.U32(role) || !cursor.U32(pathCount)) {
            return MessageBytesCorrupt(cursor.cause);
        }

        if (role > MessageBytesMaxRole) {
            return MessageBytesCorrupt("a script role is not known");
        }

        // 수를 믿기 전에 남은 byte로 확인한다(손상 수가 큰 할당이 되지 않게 — 곱은 32비트 usize에서
        // 넘칠 수 있어 나눗셈으로 비교한다).
        if (pathCount > cursor.reader.Remaining() / MessageBytesGuidBytes) {
            return MessageBytesCorrupt("a call path runs past the bytes");
        }

        if (severity > MessageBytesMaxSeverity) {
            return MessageBytesCorrupt("a severity is not known");
        }

        if (code >= PlumeCompileMessageCodeCount) {
            return MessageBytesCorrupt("a message code is not known");
        }

        const PlumeCompileMessageCode messageCode = static_cast<PlumeCompileMessageCode>(code);
        if (static_cast<PlumeCompileSeverity>(severity) !=
            PlumeCompileMessageSeverity(messageCode)) {
            return MessageBytesCorrupt("a severity does not match its message code");
        }

        PlumeCompileMessage message(allocator);
        message.severity = static_cast<PlumeCompileSeverity>(severity);
        message.code = messageCode;
        message.node = Guid{high, low};
        message.line = line;
        message.column = column;
        message.emitter = Guid{emitterHigh, emitterLow};
        message.role = static_cast<PlumeScriptRole>(role);
        if (!message.callPath.TryReserve(pathCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 step = 0; step < pathCount; ++step) {
            uint64 openerHigh = 0;
            uint64 openerLow = 0;
            if (!cursor.U64(openerHigh) || !cursor.U64(openerLow)) {
                return MessageBytesCorrupt(cursor.cause);
            }

            if (!message.callPath.TryPushBack(Guid{openerHigh, openerLow})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        StringView detail;
        StringView suggestion;
        if (!cursor.Text(detail) || !cursor.Text(suggestion)) {
            return MessageBytesCorrupt(cursor.cause);
        }

        if (!message.subject.TryAppend(subject) || !message.detail.TryAppend(detail) ||
            !message.suggestion.TryAppend(suggestion) || !pins.TryPushBack(pin) ||
            !read.TryPushBack(Move(message))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!cursor.reader.AtEnd()) {
        return MessageBytesCorrupt("bytes remain after the messages");
    }

    for (usize index = 0; index < read.Size(); ++index) {
        if (pins[index].IsEmpty()) {
            continue;
        }

        auto interned = names.TryIntern(pins[index]);
        if (!interned) {
            if (interned.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return MessageBytesCorrupt("a pin name cannot be a name");
        }

        read[index].pin = interned.Value();
    }

    out = Move(read);
    return Result<void>::Success();
}

} // namespace rocks
