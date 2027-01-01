#include "AgentChatAcpDialect.h"

#include "AgentChatAcpReading.h"
#include "AgentChatJson.h"
#include "AgentChatToolReading.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>

#include <stdio.h>

namespace rocks::editor {

namespace {

constexpr uint64 AcpVersion = 1;
constexpr int64 AcpAuthRequired = -32000;
constexpr int64 JsonRpcMethodNotFound = -32601;
constexpr JsonWriterOptions Compact{.compact = true};

int64 CodeOf(JsonValue error) noexcept {
    const JsonValue code = error.Find("code");
    const auto value =
        code.IsNumber() ? code.TryGetInt64() : Result<int64>::Failure(ErrorCode::NotFound);
    return value ? value.Value() : 0;
}

AgentChatOption* FindOption(Array<AgentChatOption>& options, StringView id) noexcept {
    for (AgentChatOption& option : options) {
        if (option.id.View() == id) {
            return &option;
        }
    }

    return nullptr;
}

Result<void> CloneInto(const Array<AgentChatOption>& from, Array<AgentChatOption>& to) noexcept {
    for (const AgentChatOption& option : from) {
        auto copy = option.TryClone(to.GetAllocator());
        const auto kept =
            copy ? to.TryPushBack(Move(copy.Value())) : Result<void>::Failure(copy.Error());
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    return Result<void>::Success();
}

bool AsksToSignIn(JsonValue error) noexcept {
    if (CodeOf(error) != AcpAuthRequired) {
        return false;
    }

    // JSON-RPC가 구현에 맡긴 첫 번호라 다른 실패에 쓰는 에이전트가 있다. 말이 없으면 ACP의 뜻이다.
    const StringView message = AgentChatTextOf(error.Find("message")).TrimAscii();
    bool asks = message.IsEmpty();
    for (const StringView word :
         {StringView("auth"), StringView("log in"), StringView("logged in"), StringView("login"),
          StringView("sign in"), StringView("signed in"), StringView("signin"),
          StringView("credential"), StringView("api key")}) {
        for (usize at = 0; at + word.ByteCount() <= message.ByteCount() && !asks; ++at) {
            asks = EqualsIgnoringAsciiCase(message.SliceBytes(at, word.ByteCount()), word);
        }
    }

    return asks;
}

} // namespace

AgentChatAcpDialect::AgentChatAcpDialect(Allocator& allocator) noexcept
    : allocator_(allocator), json_(allocator), sent_(allocator), asked_(allocator),
      options_(allocator), bridge_(allocator), directory_(allocator), token_(allocator),
      session_(allocator) {
}

Result<void> AgentChatAcpDialect::BeginRequest(Call call, StringView method,
                                               JsonWriter& json) noexcept {
    Sent sent(allocator_);
    sent.id = ++lastId_;
    sent.call = call;
    if (auto kept = sent_.TryPushBack(Move(sent)); !kept) {
        return kept;
    }

    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "jsonrpc", "2.0");
    AgentChatPutCount(json, "id", lastId_);
    AgentChatPut(json, "method", method);
    AgentChatOpenObject(json, "params");
    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::EndMessage(JsonWriter& json) noexcept {
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    return json.Finish();
}

Result<void> AgentChatAcpDialect::Open(const AgentChatCommand& command,
                                       StringBuilderBase& out) noexcept {
    sent_.Clear();
    asked_.Clear();
    options_.Clear();
    ready_ = false;
    prompting_ = false;
    takesImages_ = false;
    resumes_ = false;
    loads_ = false;
    replaying_ = false;
    configures_ = false;
    editorProcess_ = command.editorProcess;
    Result<void> copied = bridge_.TryAssign(command.bridge.View());
    if (copied) {
        copied = directory_.TryAssign(command.directory.View());
    }

    if (copied) {
        copied = token_.TryAssign(command.token.View());
    }

    if (copied) {
        copied = session_.TryAssign(command.session.View());
    }

    JsonWriter json(out, Compact);
    if (copied) {
        copied = BeginRequest(Call::Greet, "initialize", json);
    }

    if (!copied) {
        return copied;
    }

    AgentChatPutCount(json, "protocolVersion", AcpVersion);
    AgentChatOpenObject(json, "clientCapabilities");
    AgentChatOpenObject(json, "fs");
    AgentChatPutFlag(json, "readTextFile", false);
    AgentChatPutFlag(json, "writeTextFile", false);
    static_cast<void>(json.EndObject());
    AgentChatPutFlag(json, "terminal", false);
    static_cast<void>(json.EndObject());
    AgentChatOpenObject(json, "clientInfo");
    AgentChatPut(json, "name", "rocks-strata");
    AgentChatPut(json, "title", "Rocks Strata");
    AgentChatPut(json, "version", "1.0");
    static_cast<void>(json.EndObject());
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::OpenSession(Call call, StringBuilderBase& out) noexcept {
    replaying_ = call == Call::Resume && loads_;
    const StringView method = call == Call::Create ? StringView("session/new")
                              : loads_             ? StringView("session/load")
                                                   : StringView("session/resume");
    JsonWriter json(out, Compact);
    if (auto begun = BeginRequest(call, method, json); !begun) {
        return begun;
    }

    if (call == Call::Resume) {
        AgentChatPut(json, "sessionId", session_.View());
    }

    AgentChatPut(json, "cwd", directory_.View());
    static_cast<void>(json.Key("mcpServers"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "name", "rocks");
    AgentChatPut(json, "command", bridge_.View());
    static_cast<void>(json.Key("args"));
    if (auto written = WriteAgentChatBridgeArguments(editorProcess_, token_.View(), json);
        !written) {
        return written;
    }

    static_cast<void>(json.Key("env"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.EndArray());
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndArray());
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::Say(const AgentChatSay& say, StringBuilderBase& out) noexcept {
    JsonWriter json(out, Compact);
    auto written = BeginRequest(Call::Prompt, "session/prompt", json);
    if (!written) {
        return written;
    }

    prompting_ = true;
    AgentChatPut(json, "sessionId", session_.View());
    static_cast<void>(json.Key("prompt"));
    written = AgentChatWriteSay(say, AgentChatImageForm::Acp, allocator_, json);
    return written ? EndMessage(json) : Move(written);
}

Result<void> AgentChatAcpDialect::Reply(StringView id, StringView option,
                                        StringBuilderBase& out) noexcept {
    // id는 받은 JSON 그대로여야 하므로 앞머리만 손으로 쓴다.
    out.Append("{\"jsonrpc\":\"2.0\",\"id\":").Append(id).Append(",\"result\":");
    StringBuilder<256> result(out.GetAllocator());
    JsonWriter json(result, Compact);
    static_cast<void>(json.BeginObject());
    AgentChatOpenObject(json, "outcome");
    AgentChatPut(json, "outcome", option.IsEmpty() ? "cancelled" : "selected");
    if (!option.IsEmpty()) {
        AgentChatPut(json, "optionId", option);
    }

    if (auto ended = EndMessage(json); !ended) {
        return ended;
    }

    out.Append(result.View().TrimAscii()).Append("}\n");
    return out.Status();
}

bool AgentChatAcpDialect::IsAsked(StringView key) const noexcept {
    for (const String& asked : asked_) {
        if (asked.View() == key) {
            return true;
        }
    }

    return false;
}

void AgentChatAcpDialect::ForgetAsked(StringView key) noexcept {
    for (usize index = 0; index < asked_.Size(); ++index) {
        if (asked_[index].View() == key) {
            // 범위가 맞으므로 실패하지 않는다.
            static_cast<void>(asked_.TryRemoveAt(index));
            return;
        }
    }
}

Result<void> AgentChatAcpDialect::Withdraw(AgentChatSignalWriter& signals) noexcept {
    Result<void> told = Result<void>::Success();
    for (const String& key : asked_) {
        told = told ? signals.Put(AgentChatSignalKind::AskWithdrawn, key.View()) : Move(told);
    }

    asked_.Clear();
    return told;
}

Result<void> AgentChatAcpDialect::Answer(const AgentChatRequest& request,
                                         const AgentChatAnswer* answer, StringView,
                                         StringBuilderBase& out) noexcept {
    if (!IsAsked(request.key.View())) {
        return Result<void>::Success();
    }

    ForgetAsked(request.key.View());
    return Reply(request.key.View(), answer != nullptr ? answer->id.View() : StringView(), out);
}

Result<void> AgentChatAcpDialect::Choose(StringView option, StringView value,
                                         StringBuilderBase& out) noexcept {
    const AgentChatOption* known = FindOption(options_, option);
    const bool mode = known != nullptr && known->kind == AgentChatOptionKind::Mode;
    JsonWriter json(out, Compact);
    auto written = BeginRequest(Call::Choose,
                                configures_ ? StringView("session/set_config_option")
                                : mode      ? StringView("session/set_mode")
                                            : StringView("session/set_model"),
                                json);
    if (written) {
        written = sent_.Last().option.TryAssign(option);
    }

    if (written) {
        written = sent_.Last().value.TryAssign(value);
    }

    if (!written) {
        return written;
    }

    AgentChatPut(json, "sessionId", session_.View());
    if (configures_) {
        AgentChatPut(json, "configId", option);
    }

    AgentChatPut(json, configures_ ? "value" : mode ? "modeId" : "modelId", value);
    return EndMessage(json);
}

Result<void> AgentChatAcpDialect::NameChat(StringView, StringBuilderBase&) noexcept {
    // 규격에 그런 말이 없다. 지을 줄 아는 에이전트는 session_info_update로 스스로 알린다.
    return Result<void>::Success();
}

bool AgentChatAcpDialect::Cancel(StringBuilderBase& out) noexcept {
    if (!ready_ || !prompting_) {
        return false;
    }

    // 규격은 기다리던 허락을 모두 취소로 답하라고 한다.
    for (const String& key : asked_) {
        if (!Reply(key.View(), {}, out)) {
            return false;
        }
    }

    asked_.Clear();
    JsonWriter json(out, Compact);
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "jsonrpc", "2.0");
    AgentChatPut(json, "method", "session/cancel");
    AgentChatOpenObject(json, "params");
    AgentChatPut(json, "sessionId", session_.View());
    return static_cast<bool>(EndMessage(json));
}

Result<void> AgentChatAcpDialect::RefuseMethod(JsonValue id, StringBuilderBase& out) noexcept {
    JsonWriter json(out, JsonWriterOptions{.mode = JsonNumberMode::Preserve, .compact = true});
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "jsonrpc", "2.0");
    static_cast<void>(json.Key("id"));
    static_cast<void>(json.Value(id));
    AgentChatOpenObject(json, "error");
    static_cast<void>(json.Key("code"));
    static_cast<void>(json.Int64(JsonRpcMethodNotFound));
    AgentChatPut(json, "message", "Method not found");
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
        return ReadReply(root, writer, out);
    }

    if (method == "session/update") {
        return ReadUpdate(root.Find("params").Find("update"), writer);
    }

    if (method == "session/request_permission" && id.IsValid()) {
        return ReadPermission(root, writer, out);
    }

    return id.IsValid() ? RefuseMethod(id, out) : Result<void>::Success();
}

bool AgentChatAcpDialect::TakeSent(JsonValue id, Sent& sent) noexcept {
    const uint64 number = AgentChatCountOf(id);
    for (usize index = 0; number != 0 && index < sent_.Size(); ++index) {
        if (sent_[index].id == number) {
            sent = Move(sent_[index]);
            // 범위가 맞으므로 실패하지 않는다.
            static_cast<void>(sent_.TryRemoveAt(index));
            return true;
        }
    }

    return false;
}

Result<void> AgentChatAcpDialect::ReadReply(JsonValue root, AgentChatSignalWriter& signals,
                                            StringBuilderBase& out) noexcept {
    Sent sent(allocator_);
    if (!TakeSent(root.Find("id"), sent)) {
        return Result<void>::Success();
    }

    if (const JsonValue error = root.Find("error"); error.IsObject()) {
        return ReadError(sent, error, signals, out);
    }

    const JsonValue result = root.Find("result");
    switch (sent.call) {
    case Call::Greet:
        return ReadGreeting(result, signals, out);
    case Call::Resume:
    case Call::Create:
        return ReadSession(result, signals);
    case Call::Prompt:
        return ReadStop(result, signals);
    case Call::Choose:
        return ReadChosen(sent, result, signals);
    }

    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadGreeting(JsonValue result, AgentChatSignalWriter& signals,
                                               StringBuilderBase& out) noexcept {
    const JsonValue abilities = result.Find("agentCapabilities");
    takesImages_ = AgentChatFlagOf(abilities.Find("promptCapabilities").Find("image"));
    const bool resumes = abilities.Find("sessionCapabilities").Find("resume").IsObject();
    loads_ = !resumes && AgentChatFlagOf(abilities.Find("loadSession"));
    resumes_ = resumes || loads_;
    if (AgentChatCountOf(result.Find("protocolVersion")) != AcpVersion) {
        auto finished = signals.Add(AgentChatSignalKind::Finished,
                                    "The agent speaks another version of the protocol");
        if (!finished) {
            return Result<void>::Failure(finished.Error());
        }

        finished.Value()->fault = AgentChatFault::Reported;
        finished.Value()->restart = true;
        return Result<void>::Success();
    }

    if (session_.IsEmpty()) {
        return OpenSession(Call::Create, out);
    }

    if (resumes_) {
        return OpenSession(Call::Resume, out);
    }

    auto told = signals.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::Forgot);
    return told ? OpenSession(Call::Create, out) : Move(told);
}

Result<void> AgentChatAcpDialect::PutOptions(AgentChatSignalWriter& signals) noexcept {
    auto added = signals.Add(AgentChatSignalKind::Options, {});
    return added ? CloneInto(options_, added.Value()->options)
                 : Result<void>::Failure(added.Error());
}

Result<void> AgentChatAcpDialect::ReadSession(JsonValue result,
                                              AgentChatSignalWriter& signals) noexcept {
    // 이은 대화의 답에는 ID가 없을 수 있다.
    replaying_ = false;
    Result<void> read = Result<void>::Success();
    if (const StringView session = AgentChatTextOf(result.Find("sessionId")); !session.IsEmpty()) {
        read = session_.TryAssign(session);
    }

    const JsonValue configured = result.Find("configOptions");
    configures_ = configured.IsArray();
    if (read) {
        read = configures_ ? AgentChatReadAcpOptions(configured, options_)
                           : AgentChatReadAcpModes(result, options_);
    }

    if (read) {
        read = signals.Put(AgentChatSignalKind::Started, session_.View());
    }

    if (read) {
        read = PutOptions(signals);
    }

    ready_ = static_cast<bool>(read);
    return read ? signals.Put(AgentChatSignalKind::Ready, {}) : Move(read);
}

Result<void> AgentChatAcpDialect::ReadStop(JsonValue result,
                                           AgentChatSignalWriter& signals) noexcept {
    prompting_ = false;
    if (auto withdrawn = Withdraw(signals); !withdrawn) {
        return withdrawn;
    }

    const StringView reason = AgentChatTextOf(result.Find("stopReason"));
    const bool cancelled = reason == "cancelled";
    const bool done = cancelled || reason == "end_turn";
    auto finished = signals.Add(AgentChatSignalKind::Finished, done ? StringView() : reason);
    if (!finished) {
        return Result<void>::Failure(finished.Error());
    }

    AgentChatSignal& signal = *finished.Value();
    const JsonValue usage = result.Find("usage");
    signal.cancelled = cancelled;
    signal.fault = done ? AgentChatFault::None : AgentChatFault::StoppedEarly;
    signal.tokensCached = AgentChatCountOf(usage.Find("cachedReadTokens"));
    signal.tokensRead = AgentChatCountOf(usage.Find("inputTokens")) +
                        AgentChatCountOf(usage.Find("cachedWriteTokens")) + signal.tokensCached;
    signal.tokensWritten = AgentChatCountOf(usage.Find("outputTokens"));
    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadError(const Sent& sent, JsonValue error,
                                            AgentChatSignalWriter& signals,
                                            StringBuilderBase& out) noexcept {
    if (sent.call == Call::Choose) {
        return signals.Put(AgentChatSignalKind::OptionRefused, sent.option.View());
    }

    const bool signIn = AsksToSignIn(error);
    if (sent.call == Call::Resume && !signIn) {
        // 앞 대화가 없어졌다. 새로 시작하면 이번 말에는 답할 수 있다.
        auto told = signals.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::Forgot);
        return told ? OpenSession(Call::Create, out) : Move(told);
    }

    prompting_ = false;
    if (auto withdrawn = Withdraw(signals); !withdrawn) {
        return withdrawn;
    }

    auto finished =
        signals.Add(AgentChatSignalKind::Finished, AgentChatTextOf(error.Find("message")));
    if (!finished) {
        return Result<void>::Failure(finished.Error());
    }

    finished.Value()->fault = signIn ? AgentChatFault::SignIn : AgentChatFault::Reported;
    // 로그인은 다시 띄워야 읽는 에이전트가 있다. 시작하지 못한 것도 처음부터 다시 한다.
    finished.Value()->restart = signIn || !ready_;
    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadChosen(const Sent& sent, JsonValue result,
                                             AgentChatSignalWriter& signals) noexcept {
    Result<void> read = Result<void>::Success();
    if (const JsonValue all = result.Find("configOptions"); all.IsArray()) {
        read = AgentChatReadAcpOptions(all, options_);
    } else if (AgentChatOption* option = FindOption(options_, sent.option.View());
               option != nullptr) {
        read = option->current.TryAssign(sent.value.View());
    }

    if (read) {
        read = PutOptions(signals);
    }

    return read ? signals.Put(AgentChatSignalKind::OptionSet, sent.option.View()) : Move(read);
}

Result<void> AgentChatAcpDialect::ReadUpdate(JsonValue update,
                                             AgentChatSignalWriter& signals) noexcept {
    const StringView kind = AgentChatTextOf(update.Find("sessionUpdate"));
    if (kind == "config_option_update") {
        auto read = AgentChatReadAcpOptions(update.Find("configOptions"), options_);
        configures_ = true;
        return read ? PutOptions(signals) : Move(read);
    }

    if (kind == "current_mode_update") {
        AgentChatOption* mode = FindOption(options_, "mode");
        auto read = mode != nullptr
                        ? mode->current.TryAssign(AgentChatTextOf(update.Find("currentModeId")))
                        : Result<void>::Success();
        return read ? PutOptions(signals) : Move(read);
    }

    if (kind == "session_info_update") {
        const StringView title = AgentChatTextOf(update.Find("title"));
        return title.IsEmpty() ? Result<void>::Success()
                               : signals.Put(AgentChatSignalKind::Title, title);
    }

    // 대화를 이을 때 지난 말을 다시 보내는 에이전트가 있다. 화면에는 이미 있다.
    if (replaying_) {
        return Result<void>::Success();
    }

    if (kind == "agent_message_chunk" || kind == "agent_thought_chunk") {
        const StringView text = AgentChatTextOf(update.Find("content").Find("text"));
        const auto fragment = kind == "agent_message_chunk" ? AgentChatSignalKind::Fragment
                                                            : AgentChatSignalKind::ThoughtFragment;
        return text.IsEmpty() ? Result<void>::Success() : signals.Put(fragment, text);
    }

    if (kind == "tool_call" || kind == "tool_call_update") {
        AgentChatTool tool(allocator_);
        auto read = AgentChatReadAcpTool(update, tool);
        return read ? signals.PutTool(Move(tool)) : Move(read);
    }

    if (kind == "plan") {
        auto added = signals.Add(AgentChatSignalKind::Plan, {});
        return added ? AgentChatReadAcpPlan(update.Find("entries"), added.Value()->steps)
                     : Result<void>::Failure(added.Error());
    }

    if (kind == "usage_update") {
        auto added = signals.Add(AgentChatSignalKind::Usage, {});
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->contextUsed = AgentChatCountOf(update.Find("used"));
        added.Value()->contextSize = AgentChatCountOf(update.Find("size"));
    }

    return Result<void>::Success();
}

Result<void> AgentChatAcpDialect::ReadPermission(JsonValue root, AgentChatSignalWriter& signals,
                                                 StringBuilderBase& out) noexcept {
    const JsonValue params = root.Find("params");
    const JsonValue call = params.Find("toolCall");
    AgentChatRequest request(allocator_);
    AgentChatTool tool(allocator_);
    String key(allocator_);
    auto read = AgentChatWriteExact(root.Find("id"), request.key);
    if (read) {
        read = AgentChatReadAcpAnswers(params.Find("options"), request.answers);
    }

    if (read && (!prompting_ || request.answers.IsEmpty())) {
        // 묻지 않은 차례의 허락이거나 고를 것이 없다.
        return Reply(request.key.View(), {}, out);
    }

    if (read) {
        read = AgentChatReadAcpTool(call, tool);
    }

    if (read) {
        read = key.TryAssign(request.key.View());
    }

    if (read) {
        read = asked_.TryPushBack(Move(key));
    }

    if (!read) {
        return read;
    }

    read = request.tool.TryAssign(tool.id.View());
    if (read) {
        read = request.title.TryAssign(tool.title.IsEmpty() ? tool.name.View() : tool.title.View());
    }

    if (tool.kind == AgentChatToolKind::Command) {
        request.kind = AgentChatRequestKind::Command;
        // 도구의 글은 보이기 좋게 잘려 있다. 허락은 명령 전체를 보고 해야 하므로 받은 것에서 다시
        // 읽는다. 명령줄을 따로 주지 않으면 제목이 명령줄이고, 그때는 제목으로 되풀이하지 않는다.
        if (read) {
            const StringView command = AgentChatCommandOf(call.Find("rawInput")).TrimAscii();
            const bool told = !command.IsEmpty();
            read = request.detail.TryAssign(told ? command
                                                 : AgentChatTextOf(call.Find("title")).TrimAscii());
            if (read && !told) {
                request.title.Clear();
            }
        }

        if (read) {
            read = request.folder.TryAssign(AgentChatTextOf(call.Find("rawInput").Find("cwd")));
        }
    } else if (AgentChatTextOf(call.Find("kind")) == "switch_mode") {
        request.kind = AgentChatRequestKind::Plan;
        request.detail = Move(tool.output);
    } else if (!tool.files.IsEmpty()) {
        request.kind = AgentChatRequestKind::FileEdit;
        request.files = Move(tool.files);
    } else {
        request.detail = Move(tool.input);
    }

    // 도구를 먼저 알리지 않고 허락부터 묻는 에이전트가 있다.
    if (read && request.kind != AgentChatRequestKind::Plan) {
        AgentChatTool shown(allocator_);
        read = AgentChatReadAcpTool(call, shown);
        shown.state = AgentChatToolState::Waiting;
        if (read) {
            read = signals.PutTool(Move(shown));
        }
    }

    return read ? signals.Ask(Move(request)) : Move(read);
}

} // namespace rocks::editor
