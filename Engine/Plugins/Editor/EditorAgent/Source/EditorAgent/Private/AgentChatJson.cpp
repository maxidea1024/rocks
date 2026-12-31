#include "AgentChatJson.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

Result<void> Write(JsonValue value, const JsonWriterOptions& options, String& out) noexcept {
    StringBuilder<512> text(out.GetAllocator());
    JsonWriter json(text, options);
    // 첫 오류는 Finish가 돌려준다.
    static_cast<void>(json.Value(value));
    auto written = json.Finish();
    return written ? out.TryAssign(text.View().TrimAscii()) : Move(written);
}

} // namespace

StringView AgentChatTextOf(JsonValue value) noexcept {
    return value.IsString() ? value.GetString() : StringView();
}

bool AgentChatFlagOf(JsonValue value) noexcept {
    return value.IsBool() && value.GetBool();
}

uint64 AgentChatCountOf(JsonValue value) noexcept {
    const auto count = value.IsValid() && value.IsNumber()
                           ? value.TryGetUInt64()
                           : Result<uint64>::Failure(ErrorCode::NotFound);
    return count ? count.Value() : 0;
}

Result<void> AgentChatWriteShown(JsonValue value, String& out) noexcept {
    if (!value.IsValid()) {
        out.Clear();
        return Result<void>::Success();
    }

    return value.IsString() ? out.TryAssign(value.GetString()) : Write(value, {}, out);
}

Result<void> AgentChatWriteExact(JsonValue value, String& out) noexcept {
    return Write(value, {.mode = JsonNumberMode::Preserve, .compact = true}, out);
}

void AgentChatPut(JsonWriter& json, StringView key, StringView value) noexcept {
    static_cast<void>(json.Key(key));
    static_cast<void>(json.String(value));
}

void AgentChatPutFlag(JsonWriter& json, StringView key, bool value) noexcept {
    static_cast<void>(json.Key(key));
    static_cast<void>(json.Bool(value));
}

void AgentChatPutCount(JsonWriter& json, StringView key, uint64 value) noexcept {
    static_cast<void>(json.Key(key));
    static_cast<void>(json.UInt64(value));
}

void AgentChatOpenObject(JsonWriter& json, StringView key) noexcept {
    static_cast<void>(json.Key(key));
    static_cast<void>(json.BeginObject());
}

} // namespace rocks::editor
