#include "AgentChatClaudeReading.h"

#include "AgentChatJson.h"
#include "AgentChatToolReading.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

struct ToolName {
    StringView name;
    AgentChatToolKind kind;
};

constexpr ToolName ToolNames[] = {
    {"Read", AgentChatToolKind::Read},       {"Glob", AgentChatToolKind::Search},
    {"Grep", AgentChatToolKind::Search},     {"Edit", AgentChatToolKind::Edit},
    {"Write", AgentChatToolKind::Edit},      {"NotebookEdit", AgentChatToolKind::Edit},
    {"Bash", AgentChatToolKind::Command},    {"PowerShell", AgentChatToolKind::Command},
    {"WebSearch", AgentChatToolKind::Fetch}, {"WebFetch", AgentChatToolKind::Fetch},
};

constexpr StringView PlanTool = "ExitPlanMode";
constexpr StringView StepsTool = "TodoWrite";
constexpr StringView QuestionTool = "AskUserQuestion";

// 카드와 그 기록이나 할 일 목록으로 보이므로 도구 줄로는 보이지 않는다.
bool IsHidden(StringView name) noexcept {
    return name == PlanTool || name == StepsTool || name == QuestionTool;
}

Result<void> SetName(StringView name, AgentChatTool& tool) noexcept {
    if (const StringView level = AgentChatLevelToolOf(name); !level.IsEmpty()) {
        tool.kind = AgentChatToolKind::Level;
        return tool.name.TryAssign(level);
    }

    for (const ToolName& known : ToolNames) {
        if (known.name == name) {
            tool.kind = known.kind;
        }
    }

    return tool.name.TryAssign(name);
}

Result<void> ReadSteps(JsonValue todos, AgentChatSignalWriter& signals) noexcept {
    auto added = signals.Add(AgentChatSignalKind::Plan, {});
    Result<void> read = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    for (usize index = 0; read && todos.IsArray() && index < todos.Size(); ++index) {
        const JsonValue todo = todos.At(index);
        const StringView status = AgentChatTextOf(todo.Find("status"));
        AgentChatPlanStep step(signals.allocator);
        step.state = status == "completed"     ? AgentChatPlanStepState::Done
                     : status == "in_progress" ? AgentChatPlanStepState::Active
                                               : AgentChatPlanStepState::Pending;
        read = step.text.TryAssign(AgentChatTextOf(todo.Find("content")));
        if (read) {
            read = added.Value()->steps.TryPushBack(Move(step));
        }
    }

    return read;
}

Result<void> ReadToolUse(JsonValue block, AgentChatSignalWriter& signals) noexcept {
    const StringView name = AgentChatTextOf(block.Find("name"));
    const JsonValue input = block.Find("input");
    if (name == StepsTool && input.Find("todos").IsArray()) {
        return ReadSteps(input.Find("todos"), signals);
    }

    if (IsHidden(name)) {
        return Result<void>::Success();
    }

    AgentChatTool tool(signals.allocator);
    auto read = tool.id.TryAssign(AgentChatTextOf(block.Find("id")));
    if (read) {
        read = SetName(name, tool);
    }

    if (read) {
        read = AgentChatReadToolInput(input, tool);
    }

    return read ? signals.PutTool(Move(tool)) : Move(read);
}

// 고친 뒤의 파일 전체를 짓는다. 프로그램은 고치기 전 전체와 바꾼 글만 준다.
Result<void> ReplaceIn(StringView original, StringView before, StringView after, bool all,
                       String& out) noexcept {
    StringBuilder<1024> text(out.GetAllocator());
    usize begin = 0;
    while (!before.IsEmpty() && begin < original.ByteCount()) {
        const usize at = original.Find(before, StringComparison::CaseSensitive,
                                       StringSearchDirection::FromStart, begin);
        if (at == IndexNone) {
            break;
        }

        text.Append(original.SliceBytes(begin, at - begin)).Append(after);
        begin = at + before.ByteCount();
        if (!all) {
            break;
        }
    }

    text.Append(original.SliceBytes(begin, original.ByteCount() - begin));
    auto status = text.Status();
    return status ? out.TryAssign(text.View()) : Move(status);
}

Result<void> ReadFile(JsonValue result, AgentChatTool& tool) noexcept {
    const StringView path = AgentChatTextOf(result.Find("filePath"));
    if (path.IsEmpty()) {
        return Result<void>::Success();
    }

    AgentChatFileChange change(tool.id.GetAllocator());
    const JsonValue original = result.Find("originalFile");
    const JsonValue content = result.Find("content");
    change.created = AgentChatTextOf(result.Find("type")) == "create";
    change.whole = change.created || original.IsString();
    auto read = change.path.TryAssign(path);
    if (read) {
        read = change.before.TryAssign(change.whole ? AgentChatTextOf(original)
                                                    : AgentChatTextOf(result.Find("oldString")));
    }

    if (read && content.IsString()) {
        read = change.after.TryAssign(content.GetString());
    } else if (read && change.whole) {
        read = ReplaceIn(change.before.View(), AgentChatTextOf(result.Find("oldString")),
                         AgentChatTextOf(result.Find("newString")),
                         AgentChatFlagOf(result.Find("replaceAll")), change.after);
    } else if (read) {
        read = change.after.TryAssign(AgentChatTextOf(result.Find("newString")));
    }

    return read ? tool.files.TryPushBack(Move(change)) : Move(read);
}

bool WasDeclined(JsonValue notes, StringView id) noexcept {
    for (usize index = 0; notes.IsArray() && index < notes.Size(); ++index) {
        const JsonValue note = notes.At(index);
        if (AgentChatTextOf(note.Find("id")) == id) {
            return AgentChatTextOf(note.Find("permission_decision").Find("decision")) == "reject";
        }
    }

    return false;
}

Result<void> AddAnswer(StringView id, AgentChatAnswerRole role,
                       AgentChatRequest& request) noexcept {
    AgentChatAnswer answer(request.key.GetAllocator());
    answer.role = role;
    auto made = answer.id.TryAssign(id);
    return made ? request.answers.TryPushBack(Move(answer)) : Move(made);
}

Result<void> ReadQuestions(JsonValue questions, AgentChatRequest& request) noexcept {
    Allocator& allocator = request.key.GetAllocator();
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && questions.IsArray() && index < questions.Size(); ++index) {
        const JsonValue item = questions.At(index);
        const JsonValue options = item.Find("options");
        AgentChatQuestion question(allocator);
        question.multiple = AgentChatFlagOf(item.Find("multiSelect"));
        read = question.text.TryAssign(AgentChatTextOf(item.Find("question")));
        for (usize choice = 0; read && options.IsArray() && choice < options.Size(); ++choice) {
            AgentChatQuestion::Choice made(allocator);
            read = made.name.TryAssign(AgentChatTextOf(options.At(choice).Find("label")));
            if (read) {
                read = made.note.TryAssign(AgentChatTextOf(options.At(choice).Find("description")));
            }

            if (read) {
                read = question.choices.TryPushBack(Move(made));
            }
        }

        if (read) {
            read = request.questions.TryPushBack(Move(question));
        }
    }

    return read;
}

// 고치려는 것이다. 파일은 아직 바뀌지 않았다.
Result<void> ReadProposal(JsonValue input, AgentChatRequest& request) noexcept {
    const JsonValue content = input.Find("content");
    AgentChatFileChange change(request.key.GetAllocator());
    auto read = change.path.TryAssign(AgentChatTextOf(input.Find("file_path")));
    if (read) {
        read = change.before.TryAssign(AgentChatTextOf(input.Find("old_string")));
    }

    if (read) {
        read = change.after.TryAssign(
            content.IsString() ? content.GetString() : AgentChatTextOf(input.Find("new_string")));
    }

    return read ? request.files.TryPushBack(Move(change)) : Move(read);
}

} // namespace

Result<void> AgentChatReadClaudeModels(JsonValue list,
                                       Array<AgentChatClaudeModel>& models) noexcept {
    models.Clear();
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && list.IsArray() && index < list.Size(); ++index) {
        const JsonValue item = list.At(index);
        const JsonValue efforts = item.Find("supportedEffortLevels");
        AgentChatClaudeModel model(models.GetAllocator());
        model.takesAuto = AgentChatFlagOf(item.Find("supportsAutoMode"));
        read = model.choice.value.TryAssign(AgentChatTextOf(item.Find("value")));
        if (read) {
            read = model.choice.name.TryAssign(AgentChatTextOf(item.Find("displayName")));
        }

        if (read) {
            read = model.choice.note.TryAssign(AgentChatTextOf(item.Find("description")));
        }

        if (read) {
            read = model.resolved.TryAssign(AgentChatTextOf(item.Find("resolvedModel")));
        }

        for (usize level = 0; read && efforts.IsArray() && level < efforts.Size(); ++level) {
            String effort(models.GetAllocator());
            read = effort.TryAssign(AgentChatTextOf(efforts.At(level)));
            if (read) {
                read = model.efforts.TryPushBack(Move(effort));
            }
        }

        if (read) {
            read = models.TryPushBack(Move(model));
        }
    }

    return read;
}

Result<void> AgentChatReadClaudeEvent(JsonValue event, AgentChatSignalWriter& signals) noexcept {
    const JsonValue delta = event.Find("delta");
    const StringView kind = AgentChatTextOf(delta.Find("type"));
    if (kind == "text_delta") {
        return signals.Put(AgentChatSignalKind::Fragment, AgentChatTextOf(delta.Find("text")));
    }

    if (kind == "thinking_delta") {
        return signals.Put(AgentChatSignalKind::ThoughtFragment,
                           AgentChatTextOf(delta.Find("thinking")));
    }

    if (AgentChatTextOf(event.Find("type")) != "content_block_start") {
        return Result<void>::Success();
    }

    // 입력을 다 쓰기 전에 무엇을 하려는지 먼저 보인다. 생각은 글이 없는 채로 올 수 있다.
    const JsonValue block = event.Find("content_block");
    const StringView type = AgentChatTextOf(block.Find("type"));
    if (type == "thinking") {
        return signals.Put(AgentChatSignalKind::ThoughtFragment, {});
    }

    return type == "tool_use" && AgentChatTextOf(block.Find("name")) != StepsTool
               ? ReadToolUse(block, signals)
               : Result<void>::Success();
}

Result<void> AgentChatReadClaudeMessage(JsonValue message,
                                        AgentChatSignalWriter& signals) noexcept {
    const JsonValue content = message.Find("content");
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && content.IsArray() && index < content.Size(); ++index) {
        const JsonValue block = content.At(index);
        const StringView type = AgentChatTextOf(block.Find("type"));
        if (type == "text") {
            read = signals.Put(AgentChatSignalKind::Message, AgentChatTextOf(block.Find("text")));
        } else if (type == "tool_use") {
            read = ReadToolUse(block, signals);
        }
    }

    return read;
}

Result<void> AgentChatReadClaudeSubagent(StringView parent, JsonValue message,
                                         AgentChatSignalWriter& signals) noexcept {
    const JsonValue content = message.Find("content");
    StringBuilder<512> lines(signals.allocator);
    for (usize index = 0; content.IsArray() && index < content.Size(); ++index) {
        const JsonValue block = content.At(index);
        if (AgentChatTextOf(block.Find("type")) != "tool_use") {
            continue;
        }

        AgentChatTool called(signals.allocator);
        auto read = SetName(AgentChatTextOf(block.Find("name")), called);
        if (read) {
            read = AgentChatReadToolInput(block.Find("input"), called);
        }

        if (!read) {
            return read;
        }

        const StringView subject = called.subject.View();
        const usize end = subject.Find("\n");
        lines.Append(called.name.View())
            .Append(subject.IsEmpty() ? "" : " ")
            .Append(end == IndexNone ? subject : subject.SliceBytes(0, end).TrimAscii())
            .Append("\n");
    }

    if (lines.IsEmpty()) {
        return Result<void>::Success();
    }

    AgentChatTool tool(signals.allocator);
    tool.tellsState = false;
    Result<void> made = tool.id.TryAssign(parent);
    if (made) {
        made = tool.activity.TryAssign(lines.View());
    }

    return made ? signals.PutTool(Move(tool)) : Move(made);
}

Result<void> AgentChatReadClaudeResults(JsonValue root, AgentChatSignalWriter& signals) noexcept {
    const JsonValue content = root.Find("message").Find("content");
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && content.IsArray() && index < content.Size(); ++index) {
        const JsonValue block = content.At(index);
        if (AgentChatTextOf(block.Find("type")) != "tool_result") {
            continue;
        }

        AgentChatTool tool(signals.allocator);
        const StringView id = AgentChatTextOf(block.Find("tool_use_id"));
        tool.state = WasDeclined(root.Find("tool_result_meta"), id) ? AgentChatToolState::Declined
                     : AgentChatFlagOf(block.Find("is_error"))      ? AgentChatToolState::Failed
                                                                    : AgentChatToolState::Done;
        read = tool.id.TryAssign(id);
        if (read) {
            read = AgentChatReadToolOutput(block.Find("content"), tool);
        }

        if (read && tool.state == AgentChatToolState::Done) {
            read = ReadFile(root.Find("tool_use_result"), tool);
        }

        if (read) {
            read = signals.PutTool(Move(tool));
        }
    }

    return read;
}

Result<void> AgentChatReadClaudeAsk(JsonValue asked, bool rules,
                                    AgentChatRequest& request) noexcept {
    const JsonValue input = asked.Find("input");
    AgentChatTool tool(request.key.GetAllocator());
    const StringView name = AgentChatTextOf(asked.Find("tool_name"));
    auto read = SetName(name, tool);
    if (read) {
        read = AgentChatReadToolInput(input, tool);
    }

    if (read) {
        read = request.tool.TryAssign(AgentChatTextOf(asked.Find("tool_use_id")));
    }

    if (read) {
        read = request.title.TryAssign(AgentChatTextOf(asked.Find("description")));
    }

    if (read && request.title.IsEmpty()) {
        read = request.title.TryAssign(tool.name.View());
    }

    bool keeps = rules;
    if (name == QuestionTool) {
        request.kind = AgentChatRequestKind::Question;
        keeps = false;
        read = read ? ReadQuestions(input.Find("questions"), request) : Move(read);
    } else if (name == PlanTool) {
        request.kind = AgentChatRequestKind::Plan;
        keeps = false;
        read = read ? request.detail.TryAssign(AgentChatTextOf(input.Find("plan"))) : Move(read);
    } else if (tool.kind == AgentChatToolKind::Command) {
        request.kind = AgentChatRequestKind::Command;
        read = read ? request.detail.TryAssign(AgentChatTextOf(input.Find("command"))) : Move(read);
    } else if (tool.kind == AgentChatToolKind::Edit) {
        // 이 대화 동안 허용은 모드를 바꾸는 것이라 규칙이 없어도 된다.
        request.kind = AgentChatRequestKind::FileEdit;
        keeps = true;
        read = read ? ReadProposal(input, request) : Move(read);
    } else {
        request.detail = Move(tool.input);
    }

    if (read) {
        read = AddAnswer(AgentChatClaudeAnswer::Allow, AgentChatAnswerRole::AllowOnce, request);
    }

    if (read && keeps) {
        read = AddAnswer(AgentChatClaudeAnswer::AllowInChat, AgentChatAnswerRole::AllowInChat,
                         request);
    }

    return read ? AddAnswer(AgentChatClaudeAnswer::Deny, AgentChatAnswerRole::Reject, request)
                : Move(read);
}

} // namespace rocks::editor
