#include "AgentChatAcpDialect.h"

#include <Core/Move.h>

#include <stdio.h>

namespace rocks::editor {

namespace {

constexpr uint64 AcpVersion = 1;
constexpr int64 AcpAuthRequired = -32000;
constexpr int64 JsonRpcMethodNotFound = -32601;
// 도구와 허락 한 줄에 보일 상한이다.
constexpr usize ShownTitleBytes = 240;

StringView TitleOf(JsonValue tool) noexcept {
    const StringView title = AgentChatTextOf(tool.Find("title")).TrimAscii();
    return (title.IsEmpty() ? AgentChatTextOf(tool.Find("toolCallId")) : title)
        .LeftBytesAtCodePoint(ShownTitleBytes);
}

int64 CodeOf(JsonValue error) noexcept {
    const JsonValue code = error.Find("code");
    const auto value =
        code.IsValid() ? code.TryGetInt64() : Result<int64>::Failure(ErrorCode::NotFound);
    return value ? value.Value() : 0;
}

bool IsNumber(JsonValue value, uint64 expected) noexcept {
    if (!value.IsValid() || !value.IsNumber()) {
        return false;
    }

    const auto number = value.TryGetUInt64();
    return number && number.Value() == expected;
}

} // namespace

AgentChatAcpDialect::AgentChatAcpDialect(Allocator& allocator) noexcept
    : allocator_(allocator), json_(allocator), bridge_(allocator), directory_(allocator),
      session_(allocator), queued_(allocator), requests_(allocator) {
}

void AgentChatAcpDialect::BeginRequest(JsonWriter& json, StringView method) noexcept {
    awaited_ = ++lastId_;
    // 첫 오류는 Finish가 돌려준다.
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("jsonrpc"));
    static_cast<void>(json.String("2.0"));
    static_cast<void>(json.Key("id"));
    static_cast<void>(json.UInt64(awaited_));
    static_cast<void>(json.Key("method"));
    static_cast<void>(json.String(method));
    static_cast<void>(json.Key("params"));
    static_cast<void>(json.BeginObject());
}

Result<void> AgentChatAcpDialect::EndMessage(JsonWriter& json) noexcept {
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    return json.Finish();
}

Result<void> AgentChatAcpDialect::Open(const AgentChatCommand& command,
                                       StringBuilderBase& out) noexcept {
    queued_.Clear();
    requests_.Clear();
    editorProcess_ = command.editorProcess;
    Result<void> copied = bridge_.TryAssign(command.bridge.View());
    if (copied) {
        copied = directory_.TryAssign(command.directory.View());
    }

    if (copied) {
        copied = session_.TryAssign(command.session.View());
    }

    return copied ? Greet(out) : Move(copied);
}

Result<void> AgentChatAcpDialect::Greet(StringBuilderBase& out) noexcept {
    phase_ = Phase::Greeting;
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    BeginRequest(json, "initialize");
    static_cast<void>(json.Key("protocolVersion"));
    static_cast<void>(json.UInt64(AcpVersion));
    static_cast<void>(json.Key("clientCapabilities"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("fs"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("readTextFile"));
    static_cast<void>(json.Bool(false));
    static_cast<void>(json.Key("writeTextFile"));
    static_cast<void>(json.Bool(false));
    static_cast<void>(json.EndObject());
    static_cast<void>(json.Key("terminal"));
    static_cast<void>(json.Bool(false));
    static_cast<void>(json.EndObject());
    static_cast<void>(json.Key("clientInfo"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("name"));
    static_cast<void>(json.String("rocks-strata"));
    static_cast<void>(json.Key("title"));
    static_cast<void>(json.String("Rocks Strata"));
    static_cast<void>(json.Key("version"));
    static_cast<void>(json.String("1.0"));
    static_cast<void>(json.EndObject());
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::OpenSession(Phase phase, StringBuilderBase& out) noexcept {
    phase_ = phase;
    const bool resuming = phase == Phase::Resuming;
    char process[16];
    const int bytes = snprintf(process, sizeof(process), "%u", editorProcess_);
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    BeginRequest(json, resuming ? StringView("session/resume") : StringView("session/new"));
    if (resuming) {
        static_cast<void>(json.Key("sessionId"));
        static_cast<void>(json.String(session_.View()));
    }

    static_cast<void>(json.Key("cwd"));
    static_cast<void>(json.String(directory_.View()));
    static_cast<void>(json.Key("mcpServers"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("name"));
    static_cast<void>(json.String("rocks"));
    static_cast<void>(json.Key("command"));
    static_cast<void>(json.String(bridge_.View()));
    static_cast<void>(json.Key("args"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.String("--process"));
    static_cast<void>(json.String(StringView(process, static_cast<usize>(bytes))));
    static_cast<void>(json.EndArray());
    static_cast<void>(json.Key("env"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.EndArray());
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndArray());
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::Say(StringView text, StringBuilderBase& out) noexcept {
    return phase_ == Phase::Ready ? Prompt(text, out) : queued_.TryAssign(text);
}

Result<void> AgentChatAcpDialect::Prompt(StringView text, StringBuilderBase& out) noexcept {
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    BeginRequest(json, "session/prompt");
    static_cast<void>(json.Key("sessionId"));
    static_cast<void>(json.String(session_.View()));
    static_cast<void>(json.Key("prompt"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("type"));
    static_cast<void>(json.String("text"));
    static_cast<void>(json.Key("text"));
    static_cast<void>(json.String(text));
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndArray());
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::Reply(const Request& request, StringView option,
                                        StringBuilderBase& out) noexcept {
    // id는 받은 JSON 그대로여야 하므로 앞머리만 손으로 쓴다.
    out.Append("{\"jsonrpc\":\"2.0\",\"id\":").Append(request.id.View()).Append(",\"result\":");
    StringBuilder<256> result(request.id.GetAllocator());
    JsonWriter json(result, JsonWriterOptions{.compact = true});
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("outcome"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("outcome"));
    if (option.IsEmpty()) {
        static_cast<void>(json.String("cancelled"));
    } else {
        static_cast<void>(json.String("selected"));
        static_cast<void>(json.Key("optionId"));
        static_cast<void>(json.String(option));
    }

    if (auto ended = EndMessage(json); !ended) {
        return ended;
    }

    out.Append(result.View().TrimAscii()).Append("}\n");
    return out.Status();
}

Result<void> AgentChatAcpDialect::Answer(usize option, StringBuilderBase& out) noexcept {
    if (requests_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Request& request = requests_[0];
    auto replied =
        Reply(request,
              option < request.options.Size() ? request.options[option].View() : StringView(), out);
    auto removed = requests_.TryRemoveAt(0);
    return replied ? Move(removed) : Move(replied);
}

bool AgentChatAcpDialect::Cancel(StringBuilderBase& out) noexcept {
    if (phase_ != Phase::Ready || awaited_ == 0) {
        return false;
    }

    // 규격은 기다리던 허락을 모두 취소로 답하라고 한다.
    while (!requests_.IsEmpty()) {
        if (!Answer(IndexNone, out)) {
            return false;
        }
    }

    JsonWriter json(out, JsonWriterOptions{.compact = true});
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("jsonrpc"));
    static_cast<void>(json.String("2.0"));
    static_cast<void>(json.Key("method"));
    static_cast<void>(json.String("session/cancel"));
    static_cast<void>(json.Key("params"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("sessionId"));
    static_cast<void>(json.String(session_.View()));
    return static_cast<bool>(EndMessage(json));
}

Result<void> AgentChatAcpDialect::RefuseMethod(JsonValue id, StringBuilderBase& out) noexcept {
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("jsonrpc"));
    static_cast<void>(json.String("2.0"));
    static_cast<void>(json.Key("id"));
    static_cast<void>(json.Value(id));
    static_cast<void>(json.Key("error"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("code"));
    static_cast<void>(json.Int64(JsonRpcMethodNotFound));
    static_cast<void>(json.Key("message"));
    static_cast<void>(json.String("Method not found"));
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::Read(StringView line, Array<AgentChatSignal>& signals,
                                       StringBuilderBase& out) noexcept {
    // 셸의 시작 파일이 쓴 줄처럼 규격이 아닌 것은 건너뛴다.
    if (!json_.Parse(line).Succeeded() || !json_.Root().IsObject()) {
        return Result<void>::Success();
    }

    AgentChatSignalWriter writer{allocator_, signals};
    const JsonValue root = json_.Root();
    const JsonValue id = root.Find("id");
    const StringView method = AgentChatTextOf(root.Find("method"));
    if (method.IsEmpty()) {
        return awaited_ != 0 && IsNumber(id, awaited_) ? ReadAnswer(root, writer, out)
                                                       : Result<void>::Success();
    }

    if (method == "session/update") {
        return ReadUpdate(root.Find("params").Find("update"), writer);
    }

    if (method == "session/request_permission" && id.IsValid()) {
        return ReadPermission(root, writer, out);
    }

    return id.IsValid() ? RefuseMethod(id, out) : Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadAnswer(JsonValue root, AgentChatSignalWriter& signals,
                                             StringBuilderBase& out) noexcept {
    awaited_ = 0;
    if (const JsonValue error = root.Find("error"); error.IsObject()) {
        return ReadError(error, signals, out);
    }

    const JsonValue result = root.Find("result");
    switch (phase_) {
    case Phase::Closed:
        break;
    case Phase::Greeting:
        return ReadGreeting(result, signals, out);
    case Phase::Resuming:
    case Phase::Creating:
        return ReadSession(result, signals, out);
    case Phase::Ready:
        return ReadStop(result, signals);
    }

    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadGreeting(JsonValue result, AgentChatSignalWriter& signals,
                                               StringBuilderBase& out) noexcept {
    if (!IsNumber(result.Find("protocolVersion"), AcpVersion)) {
        phase_ = Phase::Closed;
        auto finished = signals.Add(AgentChatSignalKind::Finished,
                                    "The agent does not support Agent Client Protocol version 1.");
        if (!finished) {
            return Result<void>::Failure(finished.Error());
        }

        finished.Value()->fault = AgentChatFault::Reported;
        finished.Value()->restart = true;
        return Result<void>::Success();
    }

    const JsonValue resume =
        result.Find("agentCapabilities").Find("sessionCapabilities").Find("resume");
    if (session_.IsEmpty()) {
        return OpenSession(Phase::Creating, out);
    }

    if (resume.IsObject()) {
        return OpenSession(Phase::Resuming, out);
    }

    auto told = signals.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::Forgot);
    return told ? OpenSession(Phase::Creating, out) : Move(told);
}

Result<void> AgentChatAcpDialect::ReadSession(JsonValue result, AgentChatSignalWriter& signals,
                                              StringBuilderBase& out) noexcept {
    // session/resume의 답에는 ID가 없다.
    if (phase_ == Phase::Creating) {
        if (auto copied = session_.TryAssign(AgentChatTextOf(result.Find("sessionId"))); !copied) {
            return copied;
        }
    }

    phase_ = Phase::Ready;
    auto put = signals.Put(AgentChatSignalKind::Started, session_.View());
    if (!put || queued_.IsEmpty()) {
        return put;
    }

    auto prompted = Prompt(queued_.View(), out);
    queued_.Clear();
    return prompted;
}

Result<void> AgentChatAcpDialect::ReadStop(JsonValue result,
                                           AgentChatSignalWriter& signals) noexcept {
    requests_.Clear();
    const StringView reason = AgentChatTextOf(result.Find("stopReason"));
    const bool done = reason == "end_turn" || reason == "cancelled";
    return signals.Put(AgentChatSignalKind::Finished, done ? StringView() : reason,
                       done ? AgentChatFault::None : AgentChatFault::StoppedEarly);
}

Result<void> AgentChatAcpDialect::ReadError(JsonValue error, AgentChatSignalWriter& signals,
                                            StringBuilderBase& out) noexcept {
    const bool signIn = CodeOf(error) == AcpAuthRequired;
    if (phase_ == Phase::Resuming && !signIn) {
        // 앞 대화가 없어졌다. 새로 시작하면 이번 말에는 답할 수 있다.
        auto told = signals.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::Forgot);
        return told ? OpenSession(Phase::Creating, out) : Move(told);
    }

    requests_.Clear();
    auto finished =
        signals.Add(AgentChatSignalKind::Finished, AgentChatTextOf(error.Find("message")));
    if (!finished) {
        return Result<void>::Failure(finished.Error());
    }

    finished.Value()->fault = signIn ? AgentChatFault::SignIn : AgentChatFault::Reported;
    // 로그인은 다시 띄워야 읽는 에이전트가 있다. 시작하지 못한 것도 처음부터 다시 한다.
    finished.Value()->restart = signIn || phase_ != Phase::Ready;
    if (finished.Value()->restart) {
        phase_ = Phase::Closed;
    }

    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadUpdate(JsonValue update,
                                             AgentChatSignalWriter& signals) noexcept {
    const StringView kind = AgentChatTextOf(update.Find("sessionUpdate"));
    if (kind == "agent_message_chunk") {
        const StringView text = AgentChatTextOf(update.Find("content").Find("text"));
        return text.IsEmpty() ? Result<void>::Success()
                              : signals.Put(AgentChatSignalKind::Fragment, text);
    }

    return kind == "tool_call" ? signals.Put(AgentChatSignalKind::Tool, TitleOf(update))
                               : Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadPermission(JsonValue root, AgentChatSignalWriter& signals,
                                                 StringBuilderBase& out) noexcept {
    const JsonValue params = root.Find("params");
    const JsonValue options = params.Find("options");
    Request request(allocator_);
    StringBuilder<64> id(allocator_);
    JsonWriter json(id, JsonWriterOptions{.mode = JsonNumberMode::Preserve, .compact = true});
    static_cast<void>(json.Value(root.Find("id")));
    Result<void> read = json.Finish();
    if (read) {
        read = request.id.TryAssign(id.View().TrimAscii());
    }

    if (!read) {
        return read;
    }

    if (awaited_ == 0 || !options.IsArray() || options.Size() == 0) {
        // 묻지 않은 차례의 허락이거나 고를 것이 없다.
        return Reply(request, {}, out);
    }

    auto added = signals.Add(AgentChatSignalKind::Permission, TitleOf(params.Find("toolCall")));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    AgentChatSignal& signal = *added.Value();
    for (usize index = 0; read && index < options.Size(); ++index) {
        const JsonValue option = options.At(index);
        String name(allocator_);
        String chosen(allocator_);
        read = name.TryAssign(AgentChatTextOf(option.Find("name")));
        if (read) {
            read = chosen.TryAssign(AgentChatTextOf(option.Find("optionId")));
        }

        if (read) {
            read = signal.options.TryPushBack(Move(name));
        }

        if (read) {
            read = request.options.TryPushBack(Move(chosen));
        }
    }

    return read ? requests_.TryPushBack(Move(request)) : Move(read);
}

} // namespace rocks::editor
