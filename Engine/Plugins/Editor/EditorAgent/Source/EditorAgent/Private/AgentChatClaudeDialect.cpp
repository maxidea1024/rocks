#include "AgentChatClaudeDialect.h"

#include "AgentChatClaudeReading.h"
#include "AgentChatJson.h"
#include "AgentChatMode.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr StringView EditorServer = "rocks";
constexpr StringView ModelOption = "model";
constexpr StringView EffortOption = "effort";
constexpr JsonWriterOptions Compact{.compact = true};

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

// 프로그램이 아는 모드의 이름이다.
StringView ProgramMode(StringView mode) noexcept {
    if (mode == AgentChatMode::Plan || mode == AgentChatMode::Auto) {
        return mode;
    }

    return mode == AgentChatMode::Bypass ? StringView("bypassPermissions") : StringView("default");
}

Result<void> AddChoice(StringView value, AgentChatOption& option) noexcept {
    AgentChatChoice choice(option.id.GetAllocator());
    auto made = choice.value.TryAssign(value);
    return made ? option.choices.TryPushBack(Move(choice)) : Move(made);
}

Result<void> Begin(StringView id, AgentChatOptionKind kind, StringView current,
                   AgentChatOption& option) noexcept {
    option.kind = kind;
    auto made = option.id.TryAssign(id);
    return made ? option.current.TryAssign(current) : Move(made);
}

uint64 ContextIn(JsonValue usage) noexcept {
    return AgentChatCountOf(usage.Find("input_tokens")) +
           AgentChatCountOf(usage.Find("cache_creation_input_tokens")) +
           AgentChatCountOf(usage.Find("cache_read_input_tokens")) +
           AgentChatCountOf(usage.Find("output_tokens"));
}

// 이 대화에만 더할 규칙이다. 프로그램이 제안한 것 가운데 규칙만 고른다. 모드와 폴더의 제안은
// 더 넓은 허락이므로 쓰지 않는다.
Result<void> ReadRules(JsonValue suggestions, String& rules) noexcept {
    for (usize index = 0; suggestions.IsArray() && index < suggestions.Size(); ++index) {
        const JsonValue suggestion = suggestions.At(index);
        if (AgentChatTextOf(suggestion.Find("type")) == "addRules" &&
            AgentChatTextOf(suggestion.Find("behavior")) == "allow") {
            return AgentChatWriteExact(suggestion.Find("rules"), rules);
        }
    }

    return Result<void>::Success();
}

} // namespace

AgentChatClaudeDialect::AgentChatClaudeDialect(Allocator& allocator) noexcept
    : allocator_(allocator), json_(allocator), sent_(allocator), asked_(allocator),
      models_(allocator), mode_(allocator), model_(allocator), effort_(allocator),
      failure_(allocator) {
}

Result<void> AgentChatClaudeDialect::BeginControl(Call call, StringView subtype,
                                                  JsonWriter& json) noexcept {
    Sent sent(allocator_);
    sent.id = ++lastId_;
    sent.call = call;
    if (auto kept = sent_.TryPushBack(Move(sent)); !kept) {
        return kept;
    }

    StringBuilder<32> id(allocator_);
    id << lastId_;
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "type", "control_request");
    AgentChatPut(json, "request_id", id.View());
    AgentChatOpenObject(json, "request");
    AgentChatPut(json, "subtype", subtype);
    return Result<void>::Success();
}

Result<void> AgentChatClaudeDialect::EndControl(JsonWriter& json) noexcept {
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    return json.Finish();
}

Result<void> AgentChatClaudeDialect::Open(const AgentChatCommand& command,
                                          StringBuilderBase& out) noexcept {
    sent_.Clear();
    asked_.Clear();
    models_.Clear();
    model_.Clear();
    effort_.Clear();
    contextUsed_ = 0;
    ready_ = false;
    initialized_ = false;
    answering_ = false;
    cancelling_ = false;
    auto begun = mode_.TryAssign(command.bypass ? AgentChatMode::Bypass : AgentChatMode::Level);
    JsonWriter json(out, Compact);
    if (begun) {
        begun = BeginControl(Call::Greet, "initialize", json);
    }

    return begun ? EndControl(json) : Move(begun);
}

Result<void> AgentChatClaudeDialect::AskSettings(StringView option,
                                                 StringBuilderBase& out) noexcept {
    JsonWriter json(out, Compact);
    auto begun = BeginControl(Call::Settings, "get_settings", json);
    if (begun) {
        begun = sent_.Last().option.TryAssign(option);
    }

    return begun ? EndControl(json) : Move(begun);
}

Result<void> AgentChatClaudeDialect::Say(const AgentChatSay& say, StringBuilderBase& out) noexcept {
    JsonWriter json(out, Compact);
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "type", "user");
    AgentChatOpenObject(json, "message");
    AgentChatPut(json, "role", "user");
    static_cast<void>(json.Key("content"));
    if (auto written = AgentChatWriteSay(say, AgentChatImageForm::Claude, allocator_, json);
        !written) {
        return written;
    }

    answering_ = true;
    return EndControl(json);
}

Result<void> AgentChatClaudeDialect::Choose(StringView option, StringView value,
                                            StringBuilderBase& out) noexcept {
    JsonWriter json(out, Compact);
    Result<void> begun = Result<void>::Success();
    if (option == AgentChatMode::Option) {
        begun = BeginControl(Call::Choose, "set_permission_mode", json);
        AgentChatPut(json, "mode", ProgramMode(value));
    } else if (option == ModelOption) {
        begun = BeginControl(Call::Choose, "set_model", json);
        AgentChatPut(json, "model", value);
    } else {
        begun = BeginControl(Call::Choose, "apply_flag_settings", json);
        AgentChatOpenObject(json, "settings");
        AgentChatPut(json, "effortLevel", value);
        static_cast<void>(json.EndObject());
    }

    if (begun) {
        begun = sent_.Last().option.TryAssign(option);
    }

    if (begun) {
        begun = sent_.Last().value.TryAssign(value);
    }

    return begun ? EndControl(json) : Move(begun);
}

Result<void> AgentChatClaudeDialect::NameChat(StringView about, StringBuilderBase& out) noexcept {
    JsonWriter json(out, Compact);
    if (auto begun = BeginControl(Call::Title, "generate_session_title", json); !begun) {
        return begun;
    }

    AgentChatPut(json, "description", about);
    AgentChatPutFlag(json, "persist", false);
    return EndControl(json);
}

bool AgentChatClaudeDialect::Cancel(StringBuilderBase& out) noexcept {
    if (!answering_) {
        return false;
    }

    // 기다리던 물음은 프로그램이 스스로 거둔다.
    asked_.Clear();
    cancelling_ = true;
    JsonWriter json(out, Compact);
    return BeginControl(Call::Interrupt, "interrupt", json) && EndControl(json);
}

Result<void> AgentChatClaudeDialect::Answer(const AgentChatRequest& request,
                                            const AgentChatAnswer* answer, StringView note,
                                            StringBuilderBase& out) noexcept {
    usize index = 0;
    while (index < asked_.Size() && asked_[index].key.View() != request.key.View()) {
        ++index;
    }

    if (index == asked_.Size()) {
        return Result<void>::Success();
    }

    const Asked asked = Move(asked_[index]);
    // 범위가 맞으므로 실패하지 않는다.
    static_cast<void>(asked_.TryRemoveAt(index));
    StringBuilder<512> key(allocator_);
    JsonWriter keyJson(key, Compact);
    static_cast<void>(keyJson.String(asked.key.View()));
    static_cast<void>(keyJson.Finish());
    // 입력과 규칙은 받은 JSON 그대로 돌려줘야 하므로 바깥은 손으로 쓴다.
    out.Append("{\"type\":\"control_response\",\"response\":{\"subtype\":\"success\","
               "\"request_id\":")
        .Append(key.View().TrimAscii())
        .Append(",\"response\":");
    if (answer == nullptr || answer->role == AgentChatAnswerRole::Reject) {
        StringBuilder<512> refusal(allocator_);
        JsonWriter json(refusal, Compact);
        static_cast<void>(json.BeginObject());
        AgentChatPut(json, "behavior", "deny");
        AgentChatPut(json, "message",
                     note.IsEmpty() ? StringView("The user declined this. Do not try it another "
                                                 "way; ask what they want instead.")
                                    : note);
        static_cast<void>(json.EndObject());
        if (auto written = json.Finish(); !written) {
            return written;
        }

        out.Append(refusal.View().TrimAscii()).Append("}}\n");
        return out.Status();
    }

    const StringView input = asked.input.View();
    out.Append("{\"behavior\":\"allow\",\"updatedInput\":");
    if (request.kind == AgentChatRequestKind::Question && input.EndsWith("}")) {
        StringBuilder<512> answers(allocator_);
        JsonWriter json(answers, Compact);
        static_cast<void>(json.BeginObject());
        for (const AgentChatQuestion& question : request.questions) {
            if (!question.answer.IsEmpty()) {
                AgentChatPut(json, question.text.View(), question.answer.View());
            }
        }

        static_cast<void>(json.EndObject());
        if (auto written = json.Finish(); !written) {
            return written;
        }

        out.Append(input.SliceBytes(0, input.ByteCount() - 1))
            .Append(",\"answers\":")
            .Append(answers.View().TrimAscii())
            .Append("}");
    } else {
        out.Append(input);
    }

    if (answer->role == AgentChatAnswerRole::AllowInChat && !asked.rules.IsEmpty()) {
        out.Append(",\"updatedPermissions\":[{\"type\":\"addRules\",\"rules\":")
            .Append(asked.rules.View())
            .Append(",\"behavior\":\"allow\",\"destination\":\"session\"}]");
    }

    out.Append("}}}\n");
    return out.Status();
}

Result<void> AgentChatClaudeDialect::Read(StringView line, Array<AgentChatSignal>& signals,
                                          StringBuilderBase& out) noexcept {
    if (!json_.Parse(line).Succeeded() || !json_.Root().IsObject()) {
        return Result<void>::Success();
    }

    AgentChatSignalWriter writer{allocator_, signals};
    const JsonValue root = json_.Root();
    const StringView type = AgentChatTextOf(root.Find("type"));
    if (type == "control_response") {
        return ReadReply(root.Find("response"), writer, out);
    }

    if (type == "control_request") {
        return ReadRequest(root, writer, out);
    }

    if (type == "control_cancel_request") {
        const StringView key = AgentChatTextOf(root.Find("request_id"));
        for (usize index = 0; index < asked_.Size(); ++index) {
            if (asked_[index].key.View() == key) {
                // 범위가 맞으므로 실패하지 않는다.
                static_cast<void>(asked_.TryRemoveAt(index));
                return writer.Put(AgentChatSignalKind::AskWithdrawn, key);
            }
        }

        return Result<void>::Success();
    }

    if (type == "result") {
        return ReadFinish(root, writer);
    }

    // 하위 에이전트의 말이다. 말은 부른 도구의 결과로 오므로 무엇을 부르는지만 그 도구에 적는다.
    if (const StringView parent = AgentChatTextOf(root.Find("parent_tool_use_id"));
        !parent.IsEmpty()) {
        return type == "assistant"
                   ? AgentChatReadClaudeSubagent(parent, root.Find("message"), writer)
                   : Result<void>::Success();
    }

    if (type == "stream_event") {
        return AgentChatReadClaudeEvent(root.Find("event"), writer);
    }

    if (type == "assistant") {
        // API에 닿지 못하면 프로그램이 오류를 답처럼 적어 보낸다. 같은 글이 차례의 끝에 다시 오므로
        // 답에 넣지 않는다.
        const StringView failure = AgentChatTextOf(root.Find("error"));
        if (auto kept = failure_.TryAssign(failure); !kept || !failure.IsEmpty()) {
            return kept;
        }

        const JsonValue message = root.Find("message");
        contextUsed_ = ContextIn(message.Find("usage"));
        return AgentChatReadClaudeMessage(message, writer);
    }

    if (type == "user") {
        return AgentChatReadClaudeResults(root, writer);
    }

    const StringView subtype =
        type == "system" ? AgentChatTextOf(root.Find("subtype")) : StringView();
    if (subtype == "api_retry") {
        return writer.Put(AgentChatSignalKind::Retry, AgentChatTextOf(root.Find("error")));
    }

    return subtype == "init" ? ReadInit(root, writer) : Result<void>::Success();
}

Result<void> AgentChatClaudeDialect::ReadInit(JsonValue root,
                                              AgentChatSignalWriter& signals) noexcept {
    // 프로그램은 차례마다 시작을 알린다. 연결 실패는 한 번만 말한다.
    const bool first = !initialized_;
    initialized_ = true;
    answering_ = true;
    auto put = signals.Put(AgentChatSignalKind::Started, AgentChatTextOf(root.Find("session_id")));
    if (put) {
        put = signals.Put(AgentChatSignalKind::Busy, {});
    }

    return put && first && FailedToReachEditor(root)
               ? signals.Put(AgentChatSignalKind::Problem, {}, AgentChatFault::NoEditor)
               : Move(put);
}

Result<void> AgentChatClaudeDialect::ReadReply(JsonValue response, AgentChatSignalWriter& signals,
                                               StringBuilderBase& out) noexcept {
    const StringView id = AgentChatTextOf(response.Find("request_id"));
    usize index = 0;
    for (; index < sent_.Size(); ++index) {
        StringBuilder<32> known(allocator_);
        known << sent_[index].id;
        if (known.View() == id) {
            break;
        }
    }

    if (index == sent_.Size()) {
        return Result<void>::Success();
    }

    const Sent sent = Move(sent_[index]);
    // 범위가 맞으므로 실패하지 않는다.
    static_cast<void>(sent_.TryRemoveAt(index));
    const bool failed = AgentChatTextOf(response.Find("subtype")) == "error";
    const JsonValue result = response.Find("response");
    switch (sent.call) {
    case Call::Greet: {
        auto read = AgentChatReadClaudeModels(result.Find("models"), models_);
        return read ? AskSettings({}, out) : Move(read);
    }
    case Call::Settings:
        return ReadSettings(sent, result.Find("applied"), signals);
    case Call::Choose: {
        if (failed) {
            return signals.Put(AgentChatSignalKind::OptionRefused, sent.option.View());
        }

        // 모델을 바꾸면 노력도 달라질 수 있으므로 다시 묻는다.
        Result<void> kept = Result<void>::Success();
        if (sent.option.View() == AgentChatMode::Option) {
            kept = mode_.TryAssign(sent.value.View());
        } else if (sent.option.View() == ModelOption) {
            kept = model_.TryAssign(sent.value.View());
        }

        return kept ? AskSettings(sent.option.View(), out) : Move(kept);
    }
    case Call::Title: {
        const StringView title = AgentChatTextOf(result.Find("title"));
        return title.IsEmpty() ? Result<void>::Success()
                               : signals.Put(AgentChatSignalKind::Title, title);
    }
    case Call::Interrupt:
        break;
    }

    return Result<void>::Success();
}

const AgentChatClaudeModel* AgentChatClaudeDialect::Model() const noexcept {
    for (const AgentChatClaudeModel& model : models_) {
        if (model.choice.value.View() == model_.View()) {
            return &model;
        }
    }

    return nullptr;
}

Result<void> AgentChatClaudeDialect::ReadSettings(const Sent& sent, JsonValue settings,
                                                  AgentChatSignalWriter& signals) noexcept {
    // 옛 판은 이 물음을 모른다. 그래도 말할 수는 있다.
    const StringView applied = AgentChatTextOf(settings.Find("model"));
    const AgentChatClaudeModel* chosen = Model();
    Result<void> read = effort_.TryAssign(AgentChatTextOf(settings.Find("effort")));
    if (read && (chosen == nullptr || chosen->resolved.View() != applied)) {
        // 별칭 여럿이 같은 모델을 가리키면 먼저 온 것(기본값)이다.
        for (const AgentChatClaudeModel& model : models_) {
            if (model.resolved.View() == applied || model.choice.value.View() == applied) {
                read = model_.TryAssign(model.choice.value.View());
                break;
            }
        }
    }

    if (read) {
        read = PutOptions(signals);
    }

    if (read && !sent.option.IsEmpty()) {
        read = signals.Put(AgentChatSignalKind::OptionSet, sent.option.View());
    }

    if (!read || ready_) {
        return read;
    }

    ready_ = true;
    return signals.Put(AgentChatSignalKind::Ready, {});
}

Result<void> AgentChatClaudeDialect::PutOptions(AgentChatSignalWriter& signals) noexcept {
    auto added = signals.Add(AgentChatSignalKind::Options, {});
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    Array<AgentChatOption>& options = added.Value()->options;
    const AgentChatClaudeModel* model = Model();
    // Auto를 받지 않는 모델에는 보이지 않는다.
    auto made = AddAgentChatModes(mode_.View(), model == nullptr || model->takesAuto, options);
    if (!made || models_.IsEmpty()) {
        return made;
    }

    AgentChatOption models(allocator_);
    made = Begin(ModelOption, AgentChatOptionKind::Model, model_.View(), models);
    for (const AgentChatClaudeModel& known : models_) {
        AgentChatChoice choice(allocator_);
        if (made) {
            made = choice.value.TryAssign(known.choice.value.View());
        }

        if (made) {
            made = choice.name.TryAssign(known.choice.name.View());
        }

        if (made) {
            made = choice.note.TryAssign(known.choice.note.View());
        }

        if (made) {
            made = models.choices.TryPushBack(Move(choice));
        }
    }

    if (made) {
        made = options.TryPushBack(Move(models));
    }

    if (!made || model == nullptr || model->efforts.IsEmpty()) {
        return made;
    }

    AgentChatOption efforts(allocator_);
    made = Begin(EffortOption, AgentChatOptionKind::Effort, effort_.View(), efforts);
    for (const String& effort : model->efforts) {
        made = made ? AddChoice(effort.View(), efforts) : Move(made);
    }

    return made ? options.TryPushBack(Move(efforts)) : Move(made);
}

Result<void> AgentChatClaudeDialect::ReadRequest(JsonValue root, AgentChatSignalWriter& signals,
                                                 StringBuilderBase& out) noexcept {
    const JsonValue asked = root.Find("request");
    const StringView key = AgentChatTextOf(root.Find("request_id"));
    if (AgentChatTextOf(asked.Find("subtype")) != "can_use_tool") {
        // 모르는 물음에 답하지 않으면 프로그램이 끝없이 기다린다.
        JsonWriter json(out, Compact);
        static_cast<void>(json.BeginObject());
        AgentChatPut(json, "type", "control_response");
        AgentChatOpenObject(json, "response");
        AgentChatPut(json, "subtype", "error");
        AgentChatPut(json, "request_id", key);
        AgentChatPut(json, "error", "Not supported");
        return EndControl(json);
    }

    Asked kept(allocator_);
    AgentChatRequest request(allocator_);
    auto read = kept.key.TryAssign(key);
    if (read) {
        read = request.key.TryAssign(key);
    }

    if (read) {
        read = AgentChatWriteExact(asked.Find("input"), kept.input);
    }

    if (read) {
        read = ReadRules(asked.Find("permission_suggestions"), kept.rules);
    }

    if (read) {
        read = AgentChatReadClaudeAsk(asked, !kept.rules.IsEmpty(), request);
    }

    if (read) {
        read = asked_.TryPushBack(Move(kept));
    }

    return read ? signals.Ask(Move(request)) : Move(read);
}

Result<void> AgentChatClaudeDialect::ReadFinish(JsonValue root,
                                                AgentChatSignalWriter& signals) noexcept {
    const bool cancelled = cancelling_;
    answering_ = false;
    cancelling_ = false;
    asked_.Clear();
    const JsonValue windows = root.Find("modelUsage");
    uint64 window = 0;
    for (usize index = 0; windows.IsObject() && index < windows.Size(); ++index) {
        const uint64 size = AgentChatCountOf(windows.ValueAt(index).Find("contextWindow"));
        window = size > window ? size : window;
    }

    if (window != 0 && contextUsed_ != 0) {
        auto usage = signals.Add(AgentChatSignalKind::Usage, {});
        if (!usage) {
            return Result<void>::Failure(usage.Error());
        }

        usage.Value()->contextUsed = contextUsed_;
        usage.Value()->contextSize = window;
    }

    const StringView subtype = AgentChatTextOf(root.Find("subtype"));
    // API와 로그인 오류는 subtype이 success이고 is_error만 참이다.
    const bool failed = !cancelled && (AgentChatFlagOf(root.Find("is_error")) ||
                                       subtype != "success" || !failure_.IsEmpty());
    StringView reason;
    if (failed) {
        const JsonValue errors = root.Find("errors");
        reason = AgentChatTextOf(root.Find("result"));
        if (reason.IsEmpty() && errors.IsArray() && errors.Size() != 0) {
            reason = AgentChatTextOf(errors.At(0));
        }

        reason = reason.IsEmpty() ? subtype : reason;
    }

    auto added = signals.Add(AgentChatSignalKind::Finished, reason);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    AgentChatSignal& signal = *added.Value();
    const JsonValue usage = root.Find("usage");
    signal.cancelled = cancelled;
    // 글은 판마다 다르다. 오류의 이름이 있으면 그것을 믿는다.
    const bool signIn = failure_.View() == "authentication_failed" || reason.Contains("/login");
    signal.fault = !failed  ? AgentChatFault::None
                   : signIn ? AgentChatFault::SignIn
                            : AgentChatFault::Reported;
    failure_.Clear();
    // 로그인은 다시 띄워야 읽는다.
    signal.restart = signal.fault == AgentChatFault::SignIn;
    signal.tokensCached = AgentChatCountOf(usage.Find("cache_read_input_tokens"));
    signal.tokensRead = AgentChatCountOf(usage.Find("input_tokens")) +
                        AgentChatCountOf(usage.Find("cache_creation_input_tokens")) +
                        signal.tokensCached;
    signal.tokensWritten = AgentChatCountOf(usage.Find("output_tokens"));
    return Result<void>::Success();
}

} // namespace rocks::editor
