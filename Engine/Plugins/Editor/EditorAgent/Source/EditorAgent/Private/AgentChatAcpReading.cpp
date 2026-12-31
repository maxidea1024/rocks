#include "AgentChatAcpReading.h"

#include "AgentChatJson.h"
#include "AgentChatToolReading.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr usize ShownTitleBytes = 240;

struct KindName {
    StringView name;
    AgentChatToolKind kind;
};

constexpr KindName KindNames[] = {
    {"read", AgentChatToolKind::Read},       {"edit", AgentChatToolKind::Edit},
    {"delete", AgentChatToolKind::Delete},   {"move", AgentChatToolKind::Move},
    {"search", AgentChatToolKind::Search},   {"execute", AgentChatToolKind::Command},
    {"think", AgentChatToolKind::Think},     {"fetch", AgentChatToolKind::Fetch},
};

AgentChatToolState StateOf(StringView status) noexcept {
    if (status == "pending") {
        return AgentChatToolState::Waiting;
    }

    if (status == "completed") {
        return AgentChatToolState::Done;
    }

    return status == "failed" ? AgentChatToolState::Failed : AgentChatToolState::Running;
}

Result<void> ReadDiffs(JsonValue content, AgentChatTool& tool) noexcept {
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && content.IsArray() && index < content.Size(); ++index) {
        const JsonValue block = content.At(index);
        if (AgentChatTextOf(block.Find("type")) != "diff") {
            continue;
        }

        AgentChatFileChange change(tool.id.GetAllocator());
        const JsonValue before = block.Find("oldText");
        // 규격은 파일 전체를 주라고 한다. 조각만 주는 에이전트의 것은 디스크의 내용과 달라서 되돌릴
        // 때 거절된다.
        change.whole = true;
        change.created = !before.IsString();
        read = change.path.TryAssign(AgentChatTextOf(block.Find("path")));
        if (read) {
            read = change.before.TryAssign(AgentChatTextOf(before));
        }

        if (read) {
            read = change.after.TryAssign(AgentChatTextOf(block.Find("newText")));
        }

        if (read) {
            read = tool.files.TryPushBack(Move(change));
        }
    }

    return read;
}

AgentChatOptionKind OptionKindOf(StringView category) noexcept {
    if (category == "mode") {
        return AgentChatOptionKind::Mode;
    }

    if (category == "model") {
        return AgentChatOptionKind::Model;
    }

    return category == "thought_level" ? AgentChatOptionKind::Effort : AgentChatOptionKind::Other;
}

Result<void> ReadChoice(JsonValue choice, StringView valueKey, AgentChatOption& option) noexcept {
    AgentChatChoice read(option.id.GetAllocator());
    const StringView value = AgentChatTextOf(choice.Find(valueKey));
    const StringView name = AgentChatTextOf(choice.Find("name"));
    auto copied = read.value.TryAssign(value);
    if (copied) {
        copied = read.name.TryAssign(name.IsEmpty() ? value : name);
    }

    if (copied) {
        copied = read.note.TryAssign(AgentChatTextOf(choice.Find("description")));
    }

    return copied ? option.choices.TryPushBack(Move(read)) : Move(copied);
}

Result<void> ReadChoices(JsonValue list, StringView valueKey, AgentChatOption& option) noexcept {
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && list.IsArray() && index < list.Size(); ++index) {
        // 묶음이면 그 안의 것을 차례대로 편다.
        const JsonValue item = list.At(index);
        const JsonValue grouped = item.Find("options");
        if (!grouped.IsArray()) {
            read = ReadChoice(item, valueKey, option);
            continue;
        }

        for (usize inner = 0; read && inner < grouped.Size(); ++inner) {
            read = ReadChoice(grouped.At(inner), valueKey, option);
        }
    }

    return read;
}

// 옛 modes와 models는 이름만 다르다.
Result<void> ReadOldOption(JsonValue state, StringView id, AgentChatOptionKind kind,
                           StringView currentKey, StringView listKey, StringView valueKey,
                           Array<AgentChatOption>& options) noexcept {
    if (!state.IsObject()) {
        return Result<void>::Success();
    }

    AgentChatOption option(options.GetAllocator());
    option.kind = kind;
    auto read = option.id.TryAssign(id);
    if (read) {
        read = option.current.TryAssign(AgentChatTextOf(state.Find(currentKey)));
    }

    if (read) {
        read = ReadChoices(state.Find(listKey), valueKey, option);
    }

    return read && !option.choices.IsEmpty() ? options.TryPushBack(Move(option)) : Move(read);
}

} // namespace

Result<void> AgentChatReadAcpTool(JsonValue call, AgentChatTool& tool) noexcept {
    const StringView title =
        AgentChatTextOf(call.Find("title")).TrimAscii().LeftBytesAtCodePoint(ShownTitleBytes);
    const StringView level = AgentChatLevelToolOf(title);
    const StringView kind = AgentChatTextOf(call.Find("kind"));
    for (const KindName& known : KindNames) {
        if (known.name == kind) {
            tool.kind = known.kind;
        }
    }

    auto read = tool.id.TryAssign(AgentChatTextOf(call.Find("toolCallId")));
    if (read && !level.IsEmpty()) {
        tool.kind = AgentChatToolKind::Level;
        read = tool.name.TryAssign(level);
    } else if (read) {
        read = tool.title.TryAssign(title);
    }

    if (read) {
        read = AgentChatReadToolInput(call.Find("rawInput"), tool);
    }

    const JsonValue content = call.Find("content");
    if (read && content.IsArray()) {
        read = AgentChatReadToolOutput(content, tool);
    }

    if (read && tool.output.IsEmpty()) {
        read = AgentChatReadToolOutput(call.Find("rawOutput"), tool);
    }

    const StringView status = AgentChatTextOf(call.Find("status"));
    tool.state = StateOf(status);
    tool.tellsState = !status.IsEmpty();
    return read ? ReadDiffs(content, tool) : Move(read);
}

Result<void> AgentChatReadAcpOptions(JsonValue list, Array<AgentChatOption>& options) noexcept {
    options.Clear();
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && list.IsArray() && index < list.Size(); ++index) {
        const JsonValue item = list.At(index);
        AgentChatOption option(options.GetAllocator());
        option.kind = OptionKindOf(AgentChatTextOf(item.Find("category")));
        read = option.id.TryAssign(AgentChatTextOf(item.Find("id")));
        if (read) {
            read = option.name.TryAssign(AgentChatTextOf(item.Find("name")));
        }

        if (read) {
            read = option.current.TryAssign(AgentChatTextOf(item.Find("currentValue")));
        }

        if (read) {
            read = ReadChoices(item.Find("options"), "value", option);
        }

        // 고를 것이 없는 종류(켜고 끄는 것 등)는 보일 방법이 없다.
        if (read && !option.choices.IsEmpty()) {
            read = options.TryPushBack(Move(option));
        }
    }

    return read;
}

Result<void> AgentChatReadAcpModes(JsonValue session, Array<AgentChatOption>& options) noexcept {
    options.Clear();
    auto read = ReadOldOption(session.Find("modes"), "mode", AgentChatOptionKind::Mode,
                              "currentModeId", "availableModes", "id", options);
    return read ? ReadOldOption(session.Find("models"), "model", AgentChatOptionKind::Model,
                                "currentModelId", "availableModels", "modelId", options)
                : Move(read);
}

Result<void> AgentChatReadAcpPlan(JsonValue entries, Array<AgentChatPlanStep>& steps) noexcept {
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && entries.IsArray() && index < entries.Size(); ++index) {
        const StringView status = AgentChatTextOf(entries.At(index).Find("status"));
        AgentChatPlanStep step(steps.GetAllocator());
        step.state = status == "completed"     ? AgentChatPlanStepState::Done
                     : status == "in_progress" ? AgentChatPlanStepState::Active
                                               : AgentChatPlanStepState::Pending;
        read = step.text.TryAssign(AgentChatTextOf(entries.At(index).Find("content")));
        if (read) {
            read = steps.TryPushBack(Move(step));
        }
    }

    return read;
}

Result<void> AgentChatReadAcpAnswers(JsonValue options, Array<AgentChatAnswer>& answers) noexcept {
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && options.IsArray() && index < options.Size(); ++index) {
        const JsonValue option = options.At(index);
        const StringView kind = AgentChatTextOf(option.Find("kind"));
        AgentChatAnswer answer(answers.GetAllocator());
        answer.role = kind == "allow_once"          ? AgentChatAnswerRole::AllowOnce
                      : kind == "allow_always"      ? AgentChatAnswerRole::AllowInChat
                      : kind.StartsWith("reject_") ? AgentChatAnswerRole::Reject
                                                    : AgentChatAnswerRole::Other;
        read = answer.id.TryAssign(AgentChatTextOf(option.Find("optionId")));
        if (read) {
            read = answer.name.TryAssign(AgentChatTextOf(option.Find("name")));
        }

        if (read) {
            read = answers.TryPushBack(Move(answer));
        }
    }

    return read;
}

} // namespace rocks::editor
