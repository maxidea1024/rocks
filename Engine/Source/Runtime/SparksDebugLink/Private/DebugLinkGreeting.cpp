#include "DebugLinkGreeting.h"

#include <Core/Containers/Span.h>
#include <Core/Text/Json.h>
#include <Platform/Process.h>

namespace rocks::sparks {

Result<void> WriteGreeting(StringBuilderBase& out, const DebugLinkGreeting& greeting) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    // JsonWriter는 첫 오류를 지니고 있다가 Finish가 돌려준다.
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key("protocol"));
    static_cast<void>(writer.UInt64(DebugLinkVersion));
    static_cast<void>(writer.Key("process"));
    static_cast<void>(writer.UInt64(platform::CurrentProcessId()));
    struct Field {
        StringView name;
        StringView value;
    };
    const Field fields[] = {
        {"project", greeting.project}, {"kind", greeting.kind}, {"error", greeting.error}};
    for (const Field& field : fields) {
        if (!field.value.IsEmpty()) {
            static_cast<void>(writer.Key(field.name));
            static_cast<void>(writer.String(field.value));
        }
    }

    if (greeting.query) {
        static_cast<void>(writer.Key("query"));
        static_cast<void>(writer.Bool(true));
    }

    static_cast<void>(writer.EndObject());
    return writer.Finish();
}

Result<void> ReadGreeting(StringView text, DebugLinkPeer& peer, bool& query) noexcept {
    JsonDocument document(peer.project.GetAllocator());
    const JsonError parsed = document.Parse(text);
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue root = document.Root();
    const JsonValue version = root.IsValid() ? root.Find("protocol") : JsonValue();
    const JsonValue process = root.IsValid() ? root.Find("process") : JsonValue();
    const auto versionNumber =
        version.IsValid() ? version.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    const auto processNumber =
        process.IsValid() ? process.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    if (!versionNumber || versionNumber.Value() > NumericLimits<uint32>::Max() || !processNumber ||
        processNumber.Value() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const JsonValue asks = root.Find("query");
    if (asks.IsValid() && !asks.IsBool()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    query = asks.IsValid() && asks.GetBool();
    peer.version = static_cast<uint32>(versionNumber.Value());
    peer.process = static_cast<uint32>(processNumber.Value());
    struct Field {
        StringView name;
        String* target;
    };
    const Field fields[] = {
        {"project", &peer.project}, {"kind", &peer.kind}, {"error", &peer.error}};
    for (const Field& field : fields) {
        const JsonValue value = root.Find(field.name);
        if (value.IsValid() && !value.IsString()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto assigned =
                field.target->TryAssign(value.IsValid() ? value.GetString() : StringView());
            !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::sparks
