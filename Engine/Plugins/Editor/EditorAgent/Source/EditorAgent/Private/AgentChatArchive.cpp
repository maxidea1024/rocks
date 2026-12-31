#include "AgentChatArchive.h"

#include "AgentChatJson.h"

#include <Core/Encoding/Base64.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr usize MaxSessionIdBytes = 128;
constexpr usize ChatIdBytes = 16;
// 기다리는 말에 붙인 그림까지 담는다. 쓴 쪽의 상한보다 넉넉하다.
constexpr JsonReadOptions WaitingOptions{.maxInputBytes = uint64{1} << 30,
                                         .maxStringBytes = uint64{64} << 20};

// 파일에 적는 이름들이다. 순서는 enum과 같고, 바꾸면 앞서 적은 대화를 읽지 못한다.
constexpr StringView TurnStates[] = {"running", "stopping", "completed",
                                     "stopped", "failed",   "interrupted"};
constexpr StringView EntryKinds[] = {"user", "answer",  "thought", "tool",
                                     "plan", "changes", "notice",  "request"};
constexpr StringView Faults[] = {"none",   "reported",        "noEditor",   "forgot",
                                 "signIn", "stoppedEarly",    "notChanged", "notStarted",
                                 "ended",  "picturesDropped", "notOffered", "damaged"};
constexpr StringView AttachmentKinds[] = {"actor", "asset", "file", "image", "log", "element"};
constexpr StringView StepStates[] = {"pending", "active", "done"};
constexpr StringView ToolKinds[] = {"other",  "level", "read",    "search", "edit",
                                    "delete", "move",  "command", "fetch",  "think"};
constexpr StringView ToolStates[] = {"waiting",  "running",   "done",   "failed",
                                     "declined", "cancelled", "unknown"};
constexpr StringView ChangeKinds[] = {"edited", "created", "deleted", "attached"};
constexpr StringView RequestKinds[] = {"other", "command", "fileEdit", "level", "plan", "question"};
constexpr StringView Outcomes[] = {"allowed", "allowedInChat", "declined", "withdrawn"};
constexpr StringView OptionKinds[] = {"mode", "model", "effort", "other"};

template <class Enum, usize Count>
void PutName(JsonWriter& json, StringView key, const StringView (&names)[Count],
             Enum value) noexcept {
    AgentChatPut(json, key, names[static_cast<usize>(value)]);
}

template <class Enum, usize Count>
Enum NameOf(JsonValue object, StringView key, const StringView (&names)[Count],
            Enum fallback) noexcept {
    const StringView name = AgentChatTextOf(object.Find(key));
    for (usize index = 0; index < Count; ++index) {
        if (names[index] == name) {
            return static_cast<Enum>(index);
        }
    }

    return fallback;
}

// 빈 글과 0과 거짓은 적지 않는다.
void PutText(JsonWriter& json, StringView key, StringView value) noexcept {
    if (!value.IsEmpty()) {
        AgentChatPut(json, key, value);
    }
}

void PutCount(JsonWriter& json, StringView key, uint64 value) noexcept {
    if (value != 0) {
        AgentChatPutCount(json, key, value);
    }
}

void PutFlag(JsonWriter& json, StringView key, bool value) noexcept {
    if (value) {
        AgentChatPutFlag(json, key, true);
    }
}

void PutTime(JsonWriter& json, StringView key, DateTime time) noexcept {
    AgentChatPutCount(json, key, static_cast<uint64>(time.Ticks()));
}

void OpenList(JsonWriter& json, StringView key) noexcept {
    static_cast<void>(json.Key(key));
    static_cast<void>(json.BeginArray());
}

DateTime TimeOf(JsonValue value) noexcept {
    const auto time = DateTime::TryFromTicks(static_cast<int64>(AgentChatCountOf(value)));
    return time ? time.Value() : DateTime();
}

// 단조 시계의 값은 다음 실행에서 뜻이 없으므로 걸린 시간만 적는다.
uint64 LengthOf(uint64 started, uint64 ended) noexcept {
    return started != 0 && ended > started ? ended - started : 0;
}

// 글들을 차례로 읽는다. 첫 할당 오류를 기억한다.
struct Reader {
    Allocator& allocator;
    Result<void> status = Result<void>::Success();

    void Keep(Result<void>&& result) noexcept {
        if (status) {
            status = Move(result);
        }
    }

    void Text(JsonValue object, StringView key, String& out) noexcept {
        Keep(out.TryAssign(AgentChatTextOf(object.Find(key))));
    }

    template <class T, class Read>
    void List(JsonValue object, StringView key, Array<T>& out, Read&& read) noexcept {
        const JsonValue list = object.Find(key);
        for (usize index = 0; list.IsArray() && index < list.Size(); ++index) {
            if (list.At(index).IsObject()) {
                T item(allocator);
                read(list.At(index), item);
                Keep(out.TryPushBack(Move(item)));
            }
        }
    }
};

void WritePicks(Span<const AgentChatPick> picks, JsonWriter& json) noexcept {
    AgentChatOpenObject(json, "picks");
    for (const AgentChatPick& pick : picks) {
        AgentChatPut(json, pick.option.View(), pick.value.View());
    }

    static_cast<void>(json.EndObject());
}

void ReadPicks(Reader& reader, JsonValue json, Array<AgentChatPick>& out) noexcept {
    const JsonValue picks = json.Find("picks");
    for (usize index = 0; picks.IsObject() && index < picks.Size(); ++index) {
        AgentChatPick pick(reader.allocator);
        reader.Keep(pick.option.TryAssign(picks.KeyAt(index)));
        reader.Keep(pick.value.TryAssign(AgentChatTextOf(picks.ValueAt(index))));
        reader.Keep(out.TryPushBack(Move(pick)));
    }
}

Result<void> Finish(JsonWriter& json) noexcept {
    static_cast<void>(json.EndObject());
    return json.Finish();
}

void WriteFile(const AgentChatFileChange& file, bool keep, JsonWriter& json) noexcept {
    static_cast<void>(json.BeginObject());
    AgentChatPut(json, "path", file.path.View());
    PutFlag(json, "created", file.created);
    if (keep) {
        PutFlag(json, "whole", file.whole);
        PutText(json, "before", file.before.View());
        PutText(json, "after", file.after.View());
    }

    static_cast<void>(json.EndObject());
}

void ReadFile(Reader& reader, JsonValue json, AgentChatFileChange& file) noexcept {
    reader.Text(json, "path", file.path);
    reader.Text(json, "before", file.before);
    reader.Text(json, "after", file.after);
    file.created = AgentChatFlagOf(json.Find("created"));
    file.whole = AgentChatFlagOf(json.Find("whole"));
}

void WriteTool(const AgentChatTool& tool, bool keepFiles, JsonWriter& json) noexcept {
    AgentChatOpenObject(json, "tool");
    PutText(json, "id", tool.id.View());
    PutText(json, "name", tool.name.View());
    PutText(json, "title", tool.title.View());
    PutText(json, "subject", tool.subject.View());
    PutText(json, "input", tool.input.View());
    PutText(json, "output", tool.output.View());
    PutText(json, "activity", tool.activity.View());
    PutFlag(json, "inputCut", tool.inputCut);
    PutFlag(json, "outputCut", tool.outputCut);
    PutName(json, "kind", ToolKinds, tool.kind);
    PutName(json, "state", ToolStates, tool.state);
    PutCount(json, "count", tool.count);
    PutCount(json, "length", LengthOf(tool.started, tool.ended));
    if (!tool.files.IsEmpty()) {
        OpenList(json, "files");
        for (const AgentChatFileChange& file : tool.files) {
            WriteFile(file, keepFiles, json);
        }

        static_cast<void>(json.EndArray());
    }

    static_cast<void>(json.EndObject());
}

void ReadTool(Reader& reader, JsonValue json, AgentChatTool& tool) noexcept {
    reader.Text(json, "id", tool.id);
    reader.Text(json, "name", tool.name);
    reader.Text(json, "title", tool.title);
    reader.Text(json, "subject", tool.subject);
    reader.Text(json, "input", tool.input);
    reader.Text(json, "output", tool.output);
    reader.Text(json, "activity", tool.activity);
    tool.inputCut = AgentChatFlagOf(json.Find("inputCut"));
    tool.outputCut = AgentChatFlagOf(json.Find("outputCut"));
    tool.kind = NameOf(json, "kind", ToolKinds, AgentChatToolKind::Other);
    tool.state = NameOf(json, "state", ToolStates, AgentChatToolState::Unknown);
    tool.count = static_cast<uint32>(AgentChatCountOf(json.Find("count")));
    tool.started = 1;
    tool.ended = 1 + AgentChatCountOf(json.Find("length"));
    reader.List(json, "files", tool.files,
                [&reader](JsonValue item, AgentChatFileChange& file) noexcept {
                    ReadFile(reader, item, file);
                });
}

void WriteDecision(const AgentChatDecision& decision, JsonWriter& json) noexcept {
    AgentChatOpenObject(json, "decision");
    PutName(json, "kind", RequestKinds, decision.kind);
    PutName(json, "outcome", Outcomes, decision.outcome);
    PutText(json, "title", decision.title.View());
    PutText(json, "detail", decision.detail.View());
    PutText(json, "answer", decision.answer.View());
    PutText(json, "note", decision.note.View());
    if (!decision.questions.IsEmpty()) {
        OpenList(json, "questions");
        for (const AgentChatQuestion& question : decision.questions) {
            static_cast<void>(json.BeginObject());
            AgentChatPut(json, "text", question.text.View());
            PutText(json, "answer", question.answer.View());
            static_cast<void>(json.EndObject());
        }

        static_cast<void>(json.EndArray());
    }

    static_cast<void>(json.EndObject());
}

void ReadDecision(Reader& reader, JsonValue json, AgentChatDecision& decision) noexcept {
    decision.kind = NameOf(json, "kind", RequestKinds, AgentChatRequestKind::Other);
    decision.outcome = NameOf(json, "outcome", Outcomes, AgentChatOutcome::Withdrawn);
    reader.Text(json, "title", decision.title);
    reader.Text(json, "detail", decision.detail);
    reader.Text(json, "answer", decision.answer);
    reader.Text(json, "note", decision.note);
    reader.List(json, "questions", decision.questions,
                [&reader](JsonValue item, AgentChatQuestion& question) noexcept {
                    reader.Text(item, "text", question.text);
                    reader.Text(item, "answer", question.answer);
                });
}

void WritePicture(Span<const uint8> png, Allocator& allocator, JsonWriter& json) noexcept {
    const auto size = Base64EncodedSize(png.Size());
    Array<char> encoded(allocator);
    if (!png.IsEmpty() && size && encoded.TryResize(size.Value()) &&
        TryBase64Encode(png, encoded.View())) {
        AgentChatPut(json, "image", StringView(encoded.Data(), encoded.Size()));
    }
}

void ReadPicture(Reader& reader, JsonValue json, Array<uint8>& png) noexcept {
    const StringView encoded = AgentChatTextOf(json.Find("image"));
    if (encoded.IsEmpty()) {
        return;
    }

    reader.Keep(png.TryResize(encoded.ByteCount() / 4 * 3 + 3));
    const auto size =
        png.IsEmpty() ? Result<usize>::Success(0) : TryBase64Decode(encoded, png.View());
    // 깨진 그림은 버린다. 글은 남는다.
    static_cast<void>(png.TryResize(size ? size.Value() : 0));
}

void WriteEdit(const AgentLevelEditRecord& edit, JsonWriter& json) noexcept {
    static_cast<void>(json.BeginObject());
    PutText(json, "title", edit.title.View());
    PutCount(json, "more", edit.more);
    OpenList(json, "changes");
    for (const AgentLevelChange& change : edit.changes) {
        static_cast<void>(json.BeginObject());
        PutName(json, "kind", ChangeKinds, change.kind);
        PutCount(json, "actor", change.actor);
        PutCount(json, "object", change.object);
        PutText(json, "name", change.name.View());
        PutText(json, "type", change.type.View());
        PutText(json, "part", change.part.View());
        PutText(json, "field", change.field.View());
        PutText(json, "before", change.before.View());
        PutText(json, "after", change.after.View());
        static_cast<void>(json.EndObject());
    }

    static_cast<void>(json.EndArray());
    static_cast<void>(json.EndObject());
}

void ReadEdit(Reader& reader, JsonValue json, AgentLevelEditRecord& edit) noexcept {
    // 거래 번호는 다음 실행에서 뜻이 없으므로 적지 않았다. 0이라 되돌릴 수 없다.
    reader.Text(json, "title", edit.title);
    edit.more = static_cast<uint32>(AgentChatCountOf(json.Find("more")));
    reader.List(json, "changes", edit.changes,
                [&reader](JsonValue item, AgentLevelChange& change) noexcept {
                    change.kind = NameOf(item, "kind", ChangeKinds, AgentLevelChangeKind::Edited);
                    change.actor = static_cast<uint32>(AgentChatCountOf(item.Find("actor")));
                    change.object = static_cast<uint32>(AgentChatCountOf(item.Find("object")));
                    reader.Text(item, "name", change.name);
                    reader.Text(item, "type", change.type);
                    reader.Text(item, "part", change.part);
                    reader.Text(item, "field", change.field);
                    reader.Text(item, "before", change.before);
                    reader.Text(item, "after", change.after);
                });
}

AgentChatTurn ReadTurn(JsonValue json) noexcept {
    AgentChatTurn turn;
    turn.number = AgentChatCountOf(json.Find("number"));
    turn.state = NameOf(json, "state", TurnStates, AgentChatTurnState::Interrupted);
    turn.when = TimeOf(json.Find("when"));
    turn.started = 1;
    turn.ended = 1 + AgentChatCountOf(json.Find("length"));
    turn.tokens = {AgentChatCountOf(json.Find("read")), AgentChatCountOf(json.Find("cached")),
                   AgentChatCountOf(json.Find("written"))};
    return turn;
}

void ReadEntry(Reader& reader, JsonValue json, AgentChatEntry& entry) noexcept {
    entry.number = AgentChatCountOf(json.Find("number"));
    entry.turn = AgentChatCountOf(json.Find("turn"));
    entry.kind = NameOf(json, "kind", EntryKinds, AgentChatEntryKind::Notice);
    entry.fault = NameOf(json, "fault", Faults, AgentChatFault::None);
    entry.when = TimeOf(json.Find("when"));
    entry.started = 1;
    entry.ended = 1 + AgentChatCountOf(json.Find("length"));
    entry.reverted = AgentChatFlagOf(json.Find("reverted"));
    reader.Text(json, "text", entry.text);
    reader.List(json, "attachments", entry.attachments,
                [&reader](JsonValue item, AgentChatAttachment& attachment) noexcept {
                    attachment.kind =
                        NameOf(item, "kind", AttachmentKinds, AgentChatAttachmentKind::File);
                    reader.Text(item, "name", attachment.name);
                    reader.Text(item, "detail", attachment.detail);
                });
    reader.List(json, "steps", entry.steps,
                [&reader](JsonValue item, AgentChatPlanStep& step) noexcept {
                    step.state = NameOf(item, "state", StepStates, AgentChatPlanStepState::Pending);
                    reader.Text(item, "text", step.text);
                });
    reader.List(json, "edits", entry.edits,
                [&reader](JsonValue item, AgentLevelEditRecord& edit) noexcept {
                    ReadEdit(reader, item, edit);
                });
    reader.List(json, "files", entry.files,
                [&reader](JsonValue item, AgentChatFileChange& file) noexcept {
                    ReadFile(reader, item, file);
                });
    if (const JsonValue tool = json.Find("tool"); tool.IsObject()) {
        auto made = UniquePtr<AgentChatTool>::TryMake(reader.allocator, reader.allocator);
        if (!made) {
            reader.Keep(Result<void>::Failure(made.Error()));
            return;
        }

        entry.tool = Move(made.Value());
        ReadTool(reader, tool, *entry.tool);
    }

    if (const JsonValue decision = json.Find("decision"); decision.IsObject()) {
        auto made = UniquePtr<AgentChatDecision>::TryMake(reader.allocator, reader.allocator);
        if (!made) {
            reader.Keep(Result<void>::Failure(made.Error()));
            return;
        }

        entry.decision = Move(made.Value());
        ReadDecision(reader, decision, *entry.decision);
    }
}

template <class T>
void PutItem(Reader& reader, Array<T>& items, T&& item) noexcept {
    for (usize index = items.Size(); index > 0; --index) {
        if (items[index - 1].number == item.number) {
            items[index - 1] = Move(item);
            return;
        }
    }

    reader.Keep(items.TryPushBack(Move(item)));
}

bool IsPlainName(StringView text) noexcept {
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char character = text.Data()[index];
        const bool plain =
            (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') || character == '-' || character == '_';
        if (!plain) {
            return false;
        }
    }

    return !text.IsEmpty() && text.Data()[0] != '-';
}

} // namespace

bool IsAgentChatSessionId(StringView text) noexcept {
    return text.ByteCount() <= MaxSessionIdBytes && IsPlainName(text);
}

bool IsAgentChatId(StringView text) noexcept {
    return text.ByteCount() == ChatIdBytes && IsPlainName(text);
}

Result<void> WriteAgentChatHeader(const AgentChatRecord& record, StringBuilderBase& out) noexcept {
    JsonWriter json(out, {.compact = true});
    static_cast<void>(json.BeginObject());
    AgentChatPutCount(json, "version", AgentChatArchiveVersion);
    AgentChatPut(json, "agent", record.agent.View());
    PutText(json, "command", record.command.View());
    return Finish(json);
}

Result<void> WriteAgentChatTurn(const AgentChatTurn& turn, StringBuilderBase& out) noexcept {
    JsonWriter json(out, {.compact = true});
    static_cast<void>(json.BeginObject());
    AgentChatOpenObject(json, "turn");
    AgentChatPutCount(json, "number", turn.number);
    PutName(json, "state", TurnStates, turn.state);
    PutTime(json, "when", turn.when);
    PutCount(json, "length", LengthOf(turn.started, turn.ended));
    PutCount(json, "read", turn.tokens.read);
    PutCount(json, "cached", turn.tokens.cached);
    PutCount(json, "written", turn.tokens.written);
    static_cast<void>(json.EndObject());
    return Finish(json);
}

Result<void> WriteAgentChatEntry(const AgentChatEntry& entry, bool keepFiles,
                                 StringBuilderBase& out) noexcept {
    JsonWriter json(out, {.compact = true});
    static_cast<void>(json.BeginObject());
    AgentChatOpenObject(json, "entry");
    AgentChatPutCount(json, "number", entry.number);
    PutCount(json, "turn", entry.turn);
    PutName(json, "kind", EntryKinds, entry.kind);
    if (entry.fault != AgentChatFault::None) {
        PutName(json, "fault", Faults, entry.fault);
    }

    PutTime(json, "when", entry.when);
    PutText(json, "text", entry.text.View());
    PutFlag(json, "reverted", entry.reverted);
    if (entry.kind == AgentChatEntryKind::Thought) {
        PutCount(json, "length", LengthOf(entry.started, entry.ended));
    }

    if (!entry.attachments.IsEmpty()) {
        OpenList(json, "attachments");
        for (const AgentChatAttachment& attachment : entry.attachments) {
            static_cast<void>(json.BeginObject());
            PutName(json, "kind", AttachmentKinds, attachment.kind);
            AgentChatPut(json, "name", attachment.name.View());
            PutText(json, "detail", attachment.detail.View());
            static_cast<void>(json.EndObject());
        }

        static_cast<void>(json.EndArray());
    }

    if (!entry.steps.IsEmpty()) {
        OpenList(json, "steps");
        for (const AgentChatPlanStep& step : entry.steps) {
            static_cast<void>(json.BeginObject());
            PutName(json, "state", StepStates, step.state);
            AgentChatPut(json, "text", step.text.View());
            static_cast<void>(json.EndObject());
        }

        static_cast<void>(json.EndArray());
    }

    if (entry.tool) {
        // 같은 내용이 차례 끝의 Changes에 한 번 더 온다. 되돌릴 내용은 거기에만 적는다.
        WriteTool(*entry.tool, false, json);
    }

    if (entry.decision) {
        WriteDecision(*entry.decision, json);
    }

    if (!entry.edits.IsEmpty()) {
        OpenList(json, "edits");
        for (const AgentLevelEditRecord& edit : entry.edits) {
            WriteEdit(edit, json);
        }

        static_cast<void>(json.EndArray());
    }

    if (!entry.files.IsEmpty()) {
        OpenList(json, "files");
        for (const AgentChatFileChange& file : entry.files) {
            WriteFile(file, keepFiles, json);
        }

        static_cast<void>(json.EndArray());
    }

    static_cast<void>(json.EndObject());
    return Finish(json);
}

Result<void> ReadAgentChatLog(StringView text, AgentChatLog& out) noexcept {
    Allocator& allocator = out.turns.GetAllocator();
    Reader reader{allocator};
    JsonDocument document(allocator);
    usize start = 0;
    bool first = true;
    while (start < text.ByteCount()) {
        const StringView rest = text.SliceBytes(start, text.ByteCount() - start);
        const usize end = rest.Find("\n");
        // 줄바꿈이 없는 마지막 줄은 쓰다 끊긴 것이다.
        const StringView line = end == IndexNone ? rest : rest.SliceBytes(0, end);
        start += end == IndexNone ? rest.ByteCount() : end + 1;
        if (line.IsEmpty()) {
            continue;
        }

        const JsonError parsed = document.Parse(line);
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!parsed.Succeeded() || !document.Root().IsObject()) {
            ++out.lost;
            continue;
        }

        const JsonValue root = document.Root();
        if (first) {
            first = false;
            out.version = static_cast<uint32>(AgentChatCountOf(root.Find("version")));
        }

        if (const JsonValue turn = root.Find("turn"); turn.IsObject()) {
            PutItem(reader, out.turns, ReadTurn(turn));
        } else if (const JsonValue entry = root.Find("entry"); entry.IsObject()) {
            AgentChatEntry item(allocator);
            ReadEntry(reader, entry, item);
            PutItem(reader, out.entries, Move(item));
        }
    }

    return Move(reader.status);
}

Result<void> WriteAgentChatRecord(const AgentChatRecord& record, StringBuilderBase& out) noexcept {
    JsonWriter json(out);
    static_cast<void>(json.BeginObject());
    AgentChatPutCount(json, "version", AgentChatArchiveVersion);
    AgentChatPut(json, "agent", record.agent.View());
    PutText(json, "command", record.command.View());
    PutText(json, "title", record.title.View());
    PutFlag(json, "titleByUser", record.titleByUser);
    PutFlag(json, "pinned", record.pinned);
    PutTime(json, "created", record.created);
    PutTime(json, "used", record.used);
    PutText(json, "session", record.session.View());
    WritePicks(record.picks.View(), json);
    return Finish(json);
}

Result<void> ReadAgentChatRecord(StringView text, AgentChatRecord& out) noexcept {
    Allocator& allocator = out.picks.GetAllocator();
    JsonDocument document(allocator);
    const JsonError parsed = document.Parse(text);
    const JsonValue root = document.Root();
    if (!parsed.Succeeded() || !root.IsObject()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (AgentChatCountOf(root.Find("version")) > AgentChatArchiveVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Reader reader{allocator};
    reader.Text(root, "agent", out.agent);
    reader.Text(root, "command", out.command);
    reader.Text(root, "title", out.title);
    out.titleByUser = AgentChatFlagOf(root.Find("titleByUser"));
    out.pinned = AgentChatFlagOf(root.Find("pinned"));
    out.created = TimeOf(root.Find("created"));
    out.used = TimeOf(root.Find("used"));
    const StringView session = AgentChatTextOf(root.Find("session"));
    reader.Keep(out.session.TryAssign(IsAgentChatSessionId(session) ? session : StringView()));
    ReadPicks(reader, root, out.picks);
    return Move(reader.status);
}

Result<void> WriteAgentChatWaiting(Span<const AgentChatWaiting> waiting,
                                   StringBuilderBase& out) noexcept {
    JsonWriter json(out, {.compact = true});
    static_cast<void>(json.BeginObject());
    AgentChatPutCount(json, "version", AgentChatArchiveVersion);
    OpenList(json, "waiting");
    for (const AgentChatWaiting& each : waiting) {
        static_cast<void>(json.BeginObject());
        AgentChatPut(json, "text", each.text.View());
        OpenList(json, "attachments");
        for (const AgentChatAttachment& attachment : each.attachments) {
            static_cast<void>(json.BeginObject());
            PutName(json, "kind", AttachmentKinds, attachment.kind);
            AgentChatPut(json, "name", attachment.name.View());
            PutText(json, "detail", attachment.detail.View());
            PutText(json, "content", attachment.content.View());
            WritePicture(attachment.image.View(), out.GetAllocator(), json);
            static_cast<void>(json.EndObject());
        }

        static_cast<void>(json.EndArray());
        static_cast<void>(json.EndObject());
    }

    static_cast<void>(json.EndArray());
    return Finish(json);
}

Result<void> ReadAgentChatWaiting(StringView text, Array<AgentChatWaiting>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    JsonDocument document(allocator);
    const JsonError parsed = document.Parse(text, WaitingOptions);
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    Reader reader{allocator};
    reader.List(document.Root(), "waiting", out,
                [&reader](JsonValue item, AgentChatWaiting& waiting) noexcept {
                    reader.Text(item, "text", waiting.text);
                    reader.List(item, "attachments", waiting.attachments,
                                [&reader](JsonValue from, AgentChatAttachment& to) noexcept {
                                    to.kind = NameOf(from, "kind", AttachmentKinds,
                                                     AgentChatAttachmentKind::File);
                                    reader.Text(from, "name", to.name);
                                    reader.Text(from, "detail", to.detail);
                                    reader.Text(from, "content", to.content);
                                    ReadPicture(reader, from, to.image);
                                });
                });
    return Move(reader.status);
}

Result<void> WriteAgentChatOptions(Span<const AgentChatKnownOptions> agents,
                                   StringBuilderBase& out) noexcept {
    JsonWriter json(out);
    static_cast<void>(json.BeginObject());
    AgentChatPutCount(json, "version", AgentChatArchiveVersion);
    OpenList(json, "agents");
    for (const AgentChatKnownOptions& known : agents) {
        static_cast<void>(json.BeginObject());
        AgentChatPut(json, "agent", known.agent.View());
        WritePicks(known.picks.View(), json);
        OpenList(json, "options");
        for (const AgentChatOption& option : known.options) {
            static_cast<void>(json.BeginObject());
            AgentChatPut(json, "id", option.id.View());
            PutText(json, "name", option.name.View());
            PutName(json, "kind", OptionKinds, option.kind);
            PutText(json, "current", option.current.View());
            OpenList(json, "choices");
            for (const AgentChatChoice& choice : option.choices) {
                static_cast<void>(json.BeginObject());
                AgentChatPut(json, "value", choice.value.View());
                PutText(json, "name", choice.name.View());
                PutText(json, "note", choice.note.View());
                static_cast<void>(json.EndObject());
            }

            static_cast<void>(json.EndArray());
            static_cast<void>(json.EndObject());
        }

        static_cast<void>(json.EndArray());
        static_cast<void>(json.EndObject());
    }

    static_cast<void>(json.EndArray());
    return Finish(json);
}

Result<void> ReadAgentChatOptions(StringView text, Array<AgentChatKnownOptions>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    JsonDocument document(allocator);
    const JsonError parsed = document.Parse(text);
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    Reader reader{allocator};
    reader.List(document.Root(), "agents", out,
                [&reader](JsonValue agent, AgentChatKnownOptions& known) noexcept {
                    reader.Text(agent, "agent", known.agent);
                    ReadPicks(reader, agent, known.picks);
                    reader.List(agent, "options", known.options,
                                [&reader](JsonValue item, AgentChatOption& option) noexcept {
                                    reader.Text(item, "id", option.id);
                                    reader.Text(item, "name", option.name);
                                    reader.Text(item, "current", option.current);
                                    option.kind = NameOf(item, "kind", OptionKinds,
                                                         AgentChatOptionKind::Other);
                                    reader.List(item, "choices", option.choices,
                                                [&reader](JsonValue from,
                                                          AgentChatChoice& choice) noexcept {
                                                    reader.Text(from, "value", choice.value);
                                                    reader.Text(from, "name", choice.name);
                                                    reader.Text(from, "note", choice.note);
                                                });
                                });
                });
    return Move(reader.status);
}

} // namespace rocks::editor
