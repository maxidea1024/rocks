#include "AgentChatClaudeDialect.h"

namespace rocks::editor {

namespace {

constexpr StringView EditorServer = "rocks";
constexpr StringView EditorToolPrefix = "mcp__rocks__";
// 도구 한 줄에 보일 인자의 상한이다.
constexpr usize ShownArgumentBytes = 160;

bool IsTrue(JsonValue value) noexcept {
    return value.IsBool() && value.GetBool();
}

uint64 CountOf(JsonValue value) noexcept {
    const auto count =
        value.IsValid() ? value.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
    return count ? count.Value() : 0;
}

bool FailedToReachEditor(JsonValue root) noexcept {
    const JsonValue servers = root.Find("mcp_servers");
    for (usize index = 0; servers.IsArray() && index < servers.Size(); ++index) {
        const JsonValue server = servers.At(index);
        if (AgentChatTextOf(server.Find("name")) == EditorServer &&
            AgentChatTextOf(server.Find("status")) == "failed") {
            return true;
        }
    }

    return false;
}

Result<void> ReadTool(JsonValue block, AgentChatSignalWriter& out) noexcept {
    StringView name = AgentChatTextOf(block.Find("name"));
    if (name.StartsWith(EditorToolPrefix, StringComparison::CaseSensitive)) {
        name = name.SliceBytes(EditorToolPrefix.ByteCount(),
                               name.ByteCount() - EditorToolPrefix.ByteCount());
    }

    StringBuilder<512> shown(out.allocator);
    shown.Append(name);
    const JsonValue input = block.Find("input");
    if (input.IsObject() && input.Size() != 0) {
        StringBuilder<512> arguments(out.allocator);
        JsonWriter writer(arguments, JsonWriterOptions{.compact = true});
        static_cast<void>(writer.Value(input));
        if (auto written = writer.Finish(); !written) {
            return written;
        }

        const StringView all = arguments.View().TrimAscii();
        const StringView cut = all.LeftBytesAtCodePoint(ShownArgumentBytes);
        shown.Append(" ").Append(cut);
        if (cut.ByteCount() < all.ByteCount()) {
            shown.Append("…");
        }
    }

    if (auto status = shown.Status(); !status) {
        return status;
    }

    return out.Put(AgentChatSignalKind::Tool, shown.View());
}

Result<void> ReadMessage(JsonValue root, AgentChatSignalWriter& out) noexcept {
    const JsonValue content = root.Find("message").Find("content");
    for (usize index = 0; content.IsArray() && index < content.Size(); ++index) {
        const JsonValue block = content.At(index);
        const StringView type = AgentChatTextOf(block.Find("type"));
        Result<void> read = Result<void>::Success();
        if (type == "text") {
            read = out.Put(AgentChatSignalKind::Message, AgentChatTextOf(block.Find("text")));
        } else if (type == "tool_use") {
            read = ReadTool(block, out);
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadFragment(JsonValue root, AgentChatSignalWriter& out) noexcept {
    const JsonValue delta = root.Find("event").Find("delta");
    if (AgentChatTextOf(delta.Find("type")) != "text_delta") {
        return Result<void>::Success();
    }

    return out.Put(AgentChatSignalKind::Fragment, AgentChatTextOf(delta.Find("text")));
}

Result<void> ReadFinish(JsonValue root, AgentChatSignalWriter& out) noexcept {
    const StringView subtype = AgentChatTextOf(root.Find("subtype"));
    // API와 로그인 오류는 subtype이 success이고 is_error만 참이다.
    const bool failed = IsTrue(root.Find("is_error")) || subtype != "success";
    StringView reason;
    if (failed) {
        const JsonValue errors = root.Find("errors");
        reason = AgentChatTextOf(root.Find("result"));
        if (reason.IsEmpty() && errors.IsArray() && errors.Size() != 0) {
            reason = AgentChatTextOf(errors.At(0));
        }

        reason = reason.IsEmpty() ? subtype : reason;
    }

    auto added = out.Add(AgentChatSignalKind::Finished, reason);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    AgentChatSignal& signal = *added.Value();
    const JsonValue usage = root.Find("usage");
    signal.fault = failed ? AgentChatFault::Reported : AgentChatFault::None;
    signal.tokensCached = CountOf(usage.Find("cache_read_input_tokens"));
    signal.tokensRead = CountOf(usage.Find("input_tokens")) +
                        CountOf(usage.Find("cache_creation_input_tokens")) + signal.tokensCached;
    signal.tokensWritten = CountOf(usage.Find("output_tokens"));
    return Result<void>::Success();
}

} // namespace

Result<void> AgentChatClaudeDialect::Open(const AgentChatCommand&, StringBuilderBase&) noexcept {
    // 이어 갈 대화와 도구는 명령줄에 있다.
    started_ = false;
    return Result<void>::Success();
}

Result<void> AgentChatClaudeDialect::Say(StringView text, StringBuilderBase& out) noexcept {
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    // 첫 오류는 Finish가 돌려준다.
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("type"));
    static_cast<void>(json.String("user"));
    static_cast<void>(json.Key("message"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("role"));
    static_cast<void>(json.String("user"));
    static_cast<void>(json.Key("content"));
    static_cast<void>(json.String(text));
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    return json.Finish();
}

Result<void> AgentChatClaudeDialect::Read(StringView line, Array<AgentChatSignal>& signals,
                                          StringBuilderBase&) noexcept {
    if (!json_.Parse(line).Succeeded() || !json_.Root().IsObject()) {
        return Result<void>::Success();
    }

    AgentChatSignalWriter out{allocator_, signals};
    const JsonValue root = json_.Root();
    const StringView type = AgentChatTextOf(root.Find("type"));
    if (type == "stream_event") {
        return ReadFragment(root, out);
    }

    if (type == "assistant") {
        return ReadMessage(root, out);
    }

    if (type == "result") {
        return ReadFinish(root, out);
    }

    const StringView subtype =
        type == "system" ? AgentChatTextOf(root.Find("subtype")) : StringView();
    if (subtype == "api_retry") {
        return out.Put(AgentChatSignalKind::Retry, AgentChatTextOf(root.Find("error")));
    }

    if (subtype != "init") {
        return Result<void>::Success();
    }

    // 프로그램은 차례마다 시작을 알린다. 연결 실패는 한 번만 말한다.
    const bool first = !started_;
    started_ = true;
    if (auto put = out.Put(AgentChatSignalKind::Started, AgentChatTextOf(root.Find("session_id")));
        !put || !first || !FailedToReachEditor(root)) {
        return put;
    }

    return out.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::NoEditor);
}

Result<void> AgentChatClaudeDialect::Answer(usize, StringBuilderBase&) noexcept {
    return Result<void>::Success();
}

bool AgentChatClaudeDialect::Cancel(StringBuilderBase&) noexcept {
    return false;
}

} // namespace rocks::editor
