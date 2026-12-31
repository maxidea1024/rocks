#include "AgentTools.h"

#include "AgentLevelEdit.h"
#include "AgentLevelEditSummary.h"
#include "AgentObjectText.h"
#include "AgentReferences.h"
#include "AgentTypes.h"
#include "AgentValueReader.h"
#include "AgentValueWriter.h"
#include "EditorAgentLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks::editor {

namespace {

// 이만큼까지의 Actor는 상태에 모두 적는다. 넘으면 타입마다 센다.
constexpr usize MaxListedActors = 40;
constexpr usize MaxListedTypes = 12;
constexpr usize MaxListedSelection = 12;
constexpr int64 DefaultFindLimit = 30;
constexpr int64 DefaultLogLimit = 20;
constexpr int64 MaxLimit = 500;
// 로그 한 줄의 상한이다.
constexpr usize MaxLogLineBytes = 400;
// 기억하는 로그 수다.
constexpr usize MaxKeptLog = 1000;

constexpr StringView AgentGuide =
    "You are connected to the open level of the Rocks Strata game editor.\n"
    "Objects are written as `#id name:Type @x,y,z ^#parent`. IDs stay valid until another level "
    "opens. Units: cm and degrees, Z up, X forward.\n"
    "Every result ends with what changed since your last call (`+` added, `-` removed, `~` "
    "edited, then the selection and new errors), so do not poll `state`.\n"
    "Put related edits in one `edit` call: it is one undo step and applies fully or not at all. "
    "You cannot save; the user does.\n\n";

// 정수 인자를 읽는다. 없거나 범위 밖이면 fallback이다.
int64 NumberArgument(JsonValue arguments, StringView key, int64 fallback, int64 limit) noexcept {
    const JsonValue value = arguments.IsValid() ? arguments.Find(key) : JsonValue();
    const auto number =
        value.IsNumber() ? value.TryGetInt64() : Result<int64>::Failure(ErrorCode::NotFound);
    return number && number.Value() >= 0 && number.Value() <= limit ? number.Value() : fallback;
}

StringView TextArgument(JsonValue arguments, StringView key) noexcept {
    const JsonValue value = arguments.IsValid() ? arguments.Find(key) : JsonValue();
    return value.IsString() ? value.GetString() : StringView();
}

bool FlagArgument(JsonValue arguments, StringView key) noexcept {
    const JsonValue value = arguments.IsValid() ? arguments.Find(key) : JsonValue();
    return value.IsBool() && value.GetBool();
}

// 프로젝트 폴더 이름이다.
StringView LastPathPart(StringView path) noexcept {
    for (usize index = path.ByteCount(); index > 0; --index) {
        const char character = path.Data()[index - 1];
        if (character == '/' || character == '\\') {
            return path.SliceBytes(index, path.ByteCount() - index);
        }
    }

    return path;
}

char LevelLetter(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return 'T';
    case LogLevel::Debug:
        return 'D';
    case LogLevel::Info:
        return 'I';
    case LogLevel::Warning:
        return 'W';
    case LogLevel::Error:
        return 'E';
    case LogLevel::Fatal:
        return 'F';
    }

    return '?';
}

// 에이전트 명령이 도는 동안만 문서가 Remote 명령을 받게 한다.
class RemoteEditScope final {
public:
    explicit RemoteEditScope(EditDocument& document) noexcept
        : document_(document), before_(document.AcceptsRemote()) {
        document_.SetAcceptsRemote(true);
    }

    ~RemoteEditScope() {
        document_.SetAcceptsRemote(before_);
    }

    RemoteEditScope(const RemoteEditScope&) = delete;
    RemoteEditScope& operator=(const RemoteEditScope&) = delete;

private:
    EditDocument& document_;
    bool before_;
};

CommandHeader RemoteHeader(const EditDocument& document) noexcept {
    CommandHeader header;
    header.document = document.Id();
    header.origin = CommandOrigin::Remote;
    return header;
}

} // namespace

// 도구 글은 에이전트가 세션마다 읽는다. 늘릴 때는 그만한 값이 있는지 본다(시험이 크기를 지킨다).
const AgentTools::Entry AgentTools::Entries[] = {
    {{.name = "state",
      .description = "Project, level, unsaved changes, selection, undo and actors. The same digest "
                     "is given when you connect.",
      .schema = R"({"type":"object","properties":{}})",
      .effect = AgentToolEffect::Reads},
     &AgentTools::State,
     false,
     false},
    {{.name = "find",
      .description = "List actors by name part and type (subclasses included). With `types`, list "
                     "actor types that can be spawned whose name contains the text.",
      .schema = R"({"type":"object","properties":{"name":{"type":"string"},)"
                R"("type":{"type":"string"},"types":{"type":"string"},)"
                R"("limit":{"type":"integer"}}})",
      .effect = AgentToolEffect::Reads},
     &AgentTools::Find,
     true,
     true},
    {{.name = "get",
      .description = "Values of objects that differ from their defaults, with the components of "
                     "actors. `paths` reads only those fields; `all` reads every field.",
      .schema = R"({"type":"object","properties":{"ids":{"type":"array","items":)"
                R"({"type":["integer","string"]}},"paths":{"type":"array","items":)"
                R"({"type":"string"}},"all":{"type":"boolean"}},"required":["ids"]})",
      .effect = AgentToolEffect::Reads},
     &AgentTools::Get,
     true,
     true},
    {{.name = "edit",
      .description =
          "Apply edits in order as one undo step. op: `set` (default; id), `spawn` (type, label), "
          "`add` a component (id, type, label; attached to `parent` or the root), `delete` (ids). "
          "at [x,y,z], rot [pitch,yaw,roll] and "
          "scale are relative to `parent`; parent null detaches. `values` maps field paths to "
          "values as `get` shows them, null clears an optional; an actor also takes fields of its "
          "components. References "
          "are \"#id\" or \"/Game/...\". `as` names a new object for later ops.",
      .schema =
          R"({"type":"object","properties":{"title":{"type":"string"},"ops":{"type":"array",)"
          R"("items":{"type":"object","properties":{"op":{"enum":["set","spawn","add","delete"]},)"
          R"("id":{"type":["integer","string"]},"ids":{"type":"array"},"type":{"type":"string"},)"
          R"("label":{"type":"string"},"as":{"type":"string"},"at":{"type":"array"},)"
          R"("rot":{"type":"array"},"scale":{"type":"array"},)"
          R"("parent":{"type":["integer","string","null"]},"values":{"type":"object"}}}}},)"
          R"("required":["ops"]})",
      .effect = AgentToolEffect::Changes},
     &AgentTools::Edit,
     true,
     true},
    {{.name = "select",
      .description = "Select objects in the editor to show them to the user. Empty clears.",
      .schema = R"({"type":"object","properties":{"ids":{"type":"array","items":)"
                R"({"type":["integer","string"]}}},"required":["ids"]})",
      .effect = AgentToolEffect::Shows},
     &AgentTools::Select,
     true,
     true},
    {{.name = "undo",
      .description = "Undo the last step, or redo it. It may be a step of the user.",
      .schema = R"({"type":"object","properties":{"redo":{"type":"boolean"}}})",
      .effect = AgentToolEffect::Changes},
     &AgentTools::Undo,
     true,
     true},
    {{.name = "assets",
      .description = "Search project assets by path part, type name part and folder.",
      .schema = R"({"type":"object","properties":{"query":{"type":"string"},)"
                R"("type":{"type":"string"},"folder":{"type":"string"},)"
                R"("limit":{"type":"integer"}}})",
      .effect = AgentToolEffect::Reads},
     &AgentTools::Assets,
     false,
     true},
    {{.name = "log",
      .description = "Newest editor log lines: number, level, category and text. `level` is info, "
                     "warning (default) or error; `since` skips lines up to that number.",
      .schema = R"({"type":"object","properties":{"level":{"enum":["info","warning","error"]},)"
                R"("since":{"type":"integer"},"limit":{"type":"integer"}}})",
      .effect = AgentToolEffect::Reads},
     &AgentTools::ReadLog,
     false,
     true},
};

AgentTools::AgentTools(Allocator& allocator) noexcept
    : allocator_(allocator), ids_(allocator), changes_(allocator, ids_), seen_(allocator),
      lastEdit_(allocator), log_(allocator) {
}

AgentTools::~AgentTools() noexcept {
    SetEditor({});
}

void AgentTools::SetEditor(const AgentEditor& editor) noexcept {
    if (editor.levels != editor_.levels) {
        if (editor_.levels != nullptr) {
            changes_.Detach();
            ids_.Clear();
            editor_.levels->RemoveListener(static_cast<EditorWorldSourceListener&>(*this));
        }

        following_ = false;
        ++world_;
        editor_.levels = nullptr;
        // 듣지 못하면 레벨이 닫힐 때 손을 떼지 못한다. 다음 프레임에 다시 해 본다.
        if (editor.levels != nullptr &&
            editor.levels->AddListener(static_cast<EditorWorldSourceListener&>(*this))) {
            editor_.levels = editor.levels;
        }
    }

    editor_.assets = editor.assets;
    editor_.types = editor.types;
    editor_.tryout = editor.tryout;
    editor_.log = editor.log;
}

void AgentTools::OnWorldReleasing(EditorWorldSource&) noexcept {
    changes_.Detach();
    ids_.Clear();
    following_ = false;
    ++world_;
}

void AgentTools::OnWorldChanged(EditorWorldSource&) noexcept {
    // 새 World는 다음 호출이 듣기 시작한다.
    ++world_;
}

void AgentTools::Forget(uint64 connection) noexcept {
    static_cast<void>(seen_.Erase(connection));
}

Span<const AgentTool> AgentTools::Tools() const noexcept {
    static constexpr usize Count = sizeof(Entries) / sizeof(Entries[0]);
    struct List {
        AgentTool tools[Count];
    };

    static const List all = [] {
        List list;
        for (usize index = 0; index < Count; ++index) {
            list.tools[index] = Entries[index].tool;
        }

        return list;
    }();
    return all.tools;
}

bool AgentTools::Follow() noexcept {
    if (editor_.levels == nullptr || !editor_.levels->IsOpen()) {
        return false;
    }

    if (!following_) {
        changes_.Attach(*editor_.levels->GetWorld());
        following_ = true;
    }

    changes_.Sync(editor_.levels->Document()->Revision());
    return true;
}

bool AgentTools::IsTryoutRunning() const noexcept {
    return editor_.tryout != nullptr && editor_.tryout->IsTryoutInProgress();
}

AgentTools::Seen AgentTools::SeenBy(uint64 connection) noexcept {
    const Seen* seen = seen_.Find(connection);
    return seen != nullptr ? *seen : Seen{};
}

void AgentTools::MarkSeen(uint64 connection) noexcept {
    Seen seen;
    seen.cursor = changes_.Cursor();
    seen.world = world_;
    seen.log = lastLog_;
    if (following_) {
        seen.selection = editor_.levels->Document()->Selection().Serial();
    }

    // 자리를 얻지 못하면 다음 호출도 처음 부르는 것으로 보아, 그 사이에 바뀐 것을 알리지 못한다.
    if (auto kept = seen_.InsertOrAssign(connection, seen); !kept) {
        Log::Warning(LogEditorAgent, "What agent {Agent} has seen could not be kept ({Error})",
                     connection, ErrorCodeName(kept.Error()));
    }
}

void AgentTools::WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppend(AgentGuide));
    static_cast<void>(Follow());
    PullLog();
    WriteDigest(out);
    MarkSeen(connection);
}

const AgentTool* AgentTools::FindTool(StringView name) noexcept {
    for (const Entry& known : Entries) {
        if (known.tool.name == name) {
            return &known.tool;
        }
    }

    return nullptr;
}

bool AgentTools::IsUserEditing() const noexcept {
    if (editor_.levels == nullptr || !editor_.levels->IsOpen()) {
        return false;
    }

    const TransactionHistory& history = editor_.levels->Document()->History();
    return history.Depth() != 0 || !history.CheckCommandEntry();
}

void AgentTools::Describe(const AgentCall& call, String& title, StringBuilderBase& lines) noexcept {
    if (!Follow()) {
        return;
    }

    if (call.name == "undo") {
        const TransactionHistory& history = editor_.levels->Document()->History();
        const bool redo = FlagArgument(call.arguments, "redo");
        lines.Append(redo ? history.NextRedoTitle() : history.NextUndoTitle());
        return;
    }

    static_cast<void>(title.TryAssign(TextArgument(call.arguments, "title").TrimAscii()));
    WriteAgentEditSummary(*editor_.levels->GetWorld(), ids_, call.arguments, lines);
}

AgentCallStatus AgentTools::Call(const AgentCall& call, StringBuilderBase& out) noexcept {
    const uint64 connection = call.connection;
    lastEdit_ = AgentLevelEditRecord(allocator_);
    const Entry* entry = nullptr;
    for (const Entry& known : Entries) {
        if (known.tool.name == call.name) {
            entry = &known;
        }
    }

    if (entry == nullptr) {
        return AgentCallStatus::UnknownTool;
    }

    // 여기까지 바뀐 것은 이 호출이 한 일이 아니다.
    const bool open = Follow();
    PullLog();
    if (entry->needsLevel && !open) {
        static_cast<void>(out.TryAppend("No level is open. Ask the user to open one."));
        return AgentCallStatus::Failed;
    }

    changes_.SetSource(connection);
    const bool done = (this->*entry->handler)(connection, call.arguments, out);
    static_cast<void>(Follow());
    changes_.SetSource(AgentChangeByUser);
    if (entry->notes) {
        WriteNotes(connection, out);
    }

    MarkSeen(connection);
    return done ? AgentCallStatus::Done : AgentCallStatus::Failed;
}

void AgentTools::WriteNotes(uint64 connection, StringBuilderBase& out) noexcept {
    // 처음 부르는 연결에는 지난번이 없다(시작 메시지 없이 바로 도구를 부르는 클라이언트).
    if (!seen_.Contains(connection)) {
        return;
    }

    const Seen seen = SeenBy(connection);
    StringBuilder<512> notes(allocator_);
    if (seen.world != world_) {
        notes.Append("another level is open and old IDs are gone; call state\n");
    } else if (!changes_.Covers(seen.cursor)) {
        notes.Append("many objects changed; call state\n");
    } else {
        static_cast<void>(changes_.WriteSince(seen.cursor, connection, notes));
    }

    if (following_ && seen.world == world_ &&
        seen.selection != editor_.levels->Document()->Selection().Serial()) {
        WriteSelection(notes);
    }

    usize errors = 0;
    for (const RingLogEntry& entry : log_) {
        errors += entry.sequence > seen.log && entry.level >= LogLevel::Error ? 1 : 0;
    }

    if (errors != 0) {
        notes.AppendFormat("{} new errors; log since={}\n", errors, seen.log);
    }

    if (!notes.IsEmpty()) {
        static_cast<void>(out.TryAppendFormat("{}-- changed since your last call\n{}",
                                              out.View().EndsWith("\n") ? "" : "\n", notes.View()));
    }
}

ObjectHandle AgentTools::ObjectOf(JsonValue id, StringBuilderBase& why) noexcept {
    uint32 number = 0;
    if (id.IsString()) {
        number = ParseAgentId(id.GetString());
    } else if (id.IsNumber()) {
        number = ParseAgentId(id.RawNumber());
    }

    World& world = *editor_.levels->GetWorld();
    const ObjectHandle object = ids_.HandleOf(number);
    if (object.IsNull() || !world.Objects().AcquireType(world.Access(), object)) {
        static_cast<void>(why.TryAppendFormat("#{} does not exist\n", number));
        return {};
    }

    return object;
}

bool AgentTools::State(uint64, JsonValue, StringBuilderBase& out) noexcept {
    WriteDigest(out);
    return true;
}

void AgentTools::WriteDigest(StringBuilderBase& out) noexcept {
    if (editor_.assets != nullptr && editor_.assets->IsOpen()) {
        const StringView root = editor_.assets->Service().Index().Layout().Root();
        static_cast<void>(out.TryAppendFormat("project {}\n", LastPathPart(root)));
    } else {
        static_cast<void>(out.TryAppend("no project is open\n"));
    }

    if (!following_) {
        static_cast<void>(out.TryAppend("no level is open\n"));
        return;
    }

    EditorLevelSession& levels = *editor_.levels;
    String path(allocator_);
    static_cast<void>(levels.LevelPath(path));
    static_cast<void>(out.TryAppendFormat("level {}{}{}\n", path.View(),
                                          levels.IsDirty() ? " (unsaved changes)" : "",
                                          levels.IsReadOnly() ? " (read-only)" : ""));
    if (IsTryoutRunning()) {
        static_cast<void>(out.TryAppend("the game is running in the editor; edits are refused\n"));
    }

    const StringView undo = levels.Document()->History().NextUndoTitle();
    if (!undo.IsEmpty()) {
        static_cast<void>(out.TryAppendFormat("last step \"{}\"\n", undo));
    }

    WriteSelection(out);
    WriteActors(out);
}

void AgentTools::WriteSelection(StringBuilderBase& out) noexcept {
    World& world = *editor_.levels->GetWorld();
    const Span<const ObjectHandle> selected = editor_.levels->Document()->Selection().Elements();
    if (selected.IsEmpty()) {
        static_cast<void>(out.TryAppend("nothing is selected\n"));
        return;
    }

    static_cast<void>(out.TryAppend("selected"));
    for (usize index = 0; index < selected.Size() && index < MaxListedSelection; ++index) {
        const ObjectHandle object = selected[index];
        const bool actor = static_cast<bool>(world.With<Actor>(object, [](Actor&) noexcept {}));
        static_cast<void>(out.TryAppendFormat(" #{} ", actor ? AgentActorId(world, ids_, object)
                                                             : ids_.IdOf(object)));
        WriteAgentName(world, object, out);
    }

    if (selected.Size() > MaxListedSelection) {
        static_cast<void>(out.TryAppendFormat(" +{} more", selected.Size() - MaxListedSelection));
    }

    static_cast<void>(out.TryAppend("\n"));
}

void AgentTools::WriteActors(StringBuilderBase& out) noexcept {
    struct TypeCount {
        TypeId type;
        usize count = 0;
    };

    World& world = *editor_.levels->GetWorld();
    Array<ObjectHandle> actors(allocator_);
    Array<TypeCount> counts(allocator_);
    usize total = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const auto listed = IsListedInEditor(world, actor);
        const auto type = world.Objects().AcquireType(world.Access(), actor);
        if (!listed || !listed.Value() || !type) {
            return;
        }

        ++total;
        if (total <= MaxListedActors) {
            static_cast<void>(actors.TryPushBack(actor));
        }

        for (TypeCount& known : counts) {
            if (known.type == type.Value().Id()) {
                ++known.count;
                return;
            }
        }

        static_cast<void>(counts.TryPushBack(TypeCount{type.Value().Id(), 1}));
    });

    static_cast<void>(out.TryAppendFormat("{} actors\n", total));
    if (total <= MaxListedActors) {
        for (const ObjectHandle actor : actors) {
            WriteAgentActorLine(world, ids_, actor, out);
            static_cast<void>(out.TryAppend("\n"));
        }

        return;
    }

    counts.Sort([](const TypeCount& left, const TypeCount& right) noexcept {
        return left.count > right.count;
    });
    for (usize index = 0; index < counts.Size() && index < MaxListedTypes; ++index) {
        const auto type = world.Objects().Types().Acquire(counts[index].type);
        if (type) {
            static_cast<void>(out.TryAppendFormat("{}{} {}", index == 0 ? "" : ", ",
                                                  AgentTypeName(type.Value()),
                                                  counts[index].count));
        }
    }

    static_cast<void>(out.TryAppend(counts.Size() > MaxListedTypes ? ", ...\n" : "\n"));
}

bool AgentTools::Find(uint64, JsonValue arguments, StringBuilderBase& out) noexcept {
    World& world = *editor_.levels->GetWorld();
    TypeRegistry& types = world.Objects().Types();
    const usize limit =
        static_cast<usize>(NumberArgument(arguments, "limit", DefaultFindLimit, MaxLimit));
    const JsonValue spawnable = arguments.IsValid() ? arguments.Find("types") : JsonValue();
    if (spawnable.IsString()) {
        if (WriteAgentTypes(types, ObjectTypeIdOf<Actor>(), spawnable.GetString(), limit, out) ==
            0) {
            static_cast<void>(out.TryAppend("no matching actor type"));
        }

        static_cast<void>(out.TryAppend("\n"));
        return true;
    }

    const StringView name = TextArgument(arguments, "name");
    const StringView typeName = TextArgument(arguments, "type");
    // 정확한 타입 이름이면 파생까지, 아니면 이름 조각으로 찾는다.
    const auto exact =
        types.AcquireByToolName(Span<const char>(typeName.Data(), typeName.ByteCount()));
    usize found = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const auto listed = IsListedInEditor(world, actor);
        const auto type = world.Objects().AcquireType(world.Access(), actor);
        if (!listed || !listed.Value() || !type) {
            return;
        }

        const bool typed =
            typeName.IsEmpty() || (exact ? type.Value().IsA(exact.Value().Id())
                                         : AgentTypeName(type.Value()).Contains(typeName));
        if (!typed) {
            return;
        }

        if (!name.IsEmpty()) {
            const auto named = world.With<Actor>(
                actor, [&](Actor& value) noexcept { return value.Label().Contains(name); });
            if (!named || !named.Value()) {
                return;
            }
        }

        if (found++ < limit) {
            WriteAgentActorLine(world, ids_, actor, out);
            static_cast<void>(out.TryAppend("\n"));
        }
    });

    if (found > limit) {
        static_cast<void>(out.TryAppendFormat("+{} more\n", found - limit));
    } else if (found == 0) {
        static_cast<void>(out.TryAppend("no matching actor\n"));
    }

    return true;
}

void AgentTools::WriteObject(ObjectHandle object, bool all, StringBuilderBase& out) noexcept {
    World& world = *editor_.levels->GetWorld();
    AgentReferences references(allocator_, world, ids_,
                               editor_.assets != nullptr && editor_.assets->IsOpen()
                                   ? &editor_.assets->Service().Index()
                                   : nullptr);
    AgentValueReader reader(allocator_, world, references);
    const auto write = [&](ObjectHandle target) noexcept {
        static_cast<void>(out.TryAppend("\n"));
        if (all) {
            reader.WriteAll(target, out);
        } else {
            reader.WriteChanged(target, out);
        }
    };

    Array<ObjectHandle> components(allocator_);
    ObjectHandle root;
    const auto actor = world.With<Actor>(object, [&](Actor& value) noexcept {
        root = value.RootComponent();
        static_cast<void>(components.TryAppend(value.Components()));
    });
    if (!actor) {
        static_cast<void>(out.TryAppendFormat("#{} ", ids_.IdOf(object)));
        WriteAgentName(world, object, out);
        write(object);
        return;
    }

    WriteAgentActorLine(world, ids_, object, out);
    write(object);
    for (const ObjectHandle component : components) {
        static_cast<void>(out.TryAppendFormat("#{} ", ids_.IdOf(component)));
        WriteAgentName(world, component, out);
        static_cast<void>(out.TryAppend(component == root ? " (root)" : ""));
        write(component);
    }
}

bool AgentTools::Get(uint64, JsonValue arguments, StringBuilderBase& out) noexcept {
    const JsonValue ids = arguments.IsValid() ? arguments.Find("ids") : JsonValue();
    if (!ids.IsArray() || ids.Size() == 0) {
        static_cast<void>(out.TryAppend("ids must be a list of object IDs"));
        return false;
    }

    World& world = *editor_.levels->GetWorld();
    AgentReferences references(allocator_, world, ids_,
                               editor_.assets != nullptr && editor_.assets->IsOpen()
                                   ? &editor_.assets->Service().Index()
                                   : nullptr);
    AgentValueReader reader(allocator_, world, references);
    const JsonValue paths = arguments.Find("paths");
    bool any = false;
    for (usize index = 0; index < ids.Size(); ++index) {
        const ObjectHandle object = ObjectOf(ids.At(index), out);
        if (object.IsNull()) {
            continue;
        }

        any = true;
        if (!paths.IsArray() || paths.Size() == 0) {
            WriteObject(object, FlagArgument(arguments, "all"), out);
            continue;
        }

        // edit와 같이 Actor로 물으면 component의 필드도 찾는다.
        Array<ObjectHandle> owners(allocator_);
        static_cast<void>(owners.TryPushBack(object));
        static_cast<void>(world.With<Actor>(object, [&](Actor& actor) noexcept {
            static_cast<void>(owners.TryPushBack(actor.RootComponent()));
            static_cast<void>(owners.TryAppend(actor.Components()));
        }));
        const auto raw = ids.At(index);
        static_cast<void>(out.TryAppendFormat(
            "#{}\n", ParseAgentId(raw.IsString() ? raw.GetString() : raw.RawNumber())));
        for (usize step = 0; step < paths.Size(); ++step) {
            const StringView path =
                paths.At(step).IsString() ? paths.At(step).GetString() : StringView();
            bool written = false;
            for (usize owner = 0; owner < owners.Size() && !written; ++owner) {
                written = !owners[owner].IsNull() && reader.WritePath(owners[owner], path, out);
            }

            if (!written) {
                static_cast<void>(out.TryAppendFormat(" {} (no such field)\n", path));
            }
        }
    }

    return any;
}

bool AgentTools::Edit(uint64 connection, JsonValue arguments, StringBuilderBase& out) noexcept {
    if (IsTryoutRunning()) {
        static_cast<void>(
            out.TryAppend("The game is running in the editor. Ask the user to stop it."));
        return false;
    }

    // 처음 부르는 연결은 아직 본 것이 없으므로 낡았다고 할 수 없다.
    AgentLevelView view;
    const Seen seen = SeenBy(connection);
    if (seen.world == world_) {
        if (!changes_.Covers(seen.cursor)) {
            static_cast<void>(out.TryAppend(
                "Many objects changed after your last call. Read what you want to edit again."));
            return false;
        }

        view = {.changes = &changes_, .cursor = seen.cursor, .reader = connection};
    }

    const RemoteEditScope remote(*editor_.levels->Document());
    AgentLevelEdit edit(allocator_, *editor_.levels, ids_,
                        editor_.assets != nullptr && editor_.assets->IsOpen()
                            ? &editor_.assets->Service().Index()
                            : nullptr,
                        view);
    return edit.Run(arguments, lastEdit_, out);
}

bool AgentTools::Select(uint64 connection, JsonValue arguments, StringBuilderBase& out) noexcept {
    const JsonValue ids = arguments.IsValid() ? arguments.Find("ids") : JsonValue();
    if (!ids.IsArray()) {
        static_cast<void>(out.TryAppend("ids must be a list of object IDs"));
        return false;
    }

    Array<ObjectHandle> objects(allocator_);
    for (usize index = 0; index < ids.Size(); ++index) {
        const ObjectHandle object = ObjectOf(ids.At(index), out);
        if (object.IsNull() || !objects.TryPushBack(object)) {
            return false;
        }
    }

    EditDocument& document = *editor_.levels->Document();
    const RemoteEditScope remote(document);
    const CommandResult selected = editor_.levels->Commands().Select(
        RemoteHeader(document),
        SelectionEdit{.mode = objects.IsEmpty() ? SelectionMode::Clear : SelectionMode::Replace,
                      .handles = objects.View()});
    if (!selected.IsSuccess()) {
        WriteAgentCommandFailure(selected, out);
        return false;
    }

    WriteSelection(out);
    // 방금 적었으므로 뒤에 또 알리지 않는다.
    Seen seen = SeenBy(connection);
    seen.selection = document.Selection().Serial();
    static_cast<void>(seen_.InsertOrAssign(connection, seen));
    return true;
}

bool AgentTools::Undo(uint64, JsonValue arguments, StringBuilderBase& out) noexcept {
    if (IsTryoutRunning()) {
        static_cast<void>(
            out.TryAppend("The game is running in the editor. Ask the user to stop it."));
        return false;
    }

    EditDocument& document = *editor_.levels->Document();
    const bool redo = FlagArgument(arguments, "redo");
    // 제목은 되돌리는 동안 옮겨지므로 미리 복사한다.
    StringBuilder<128> title(allocator_);
    title.Append(redo ? document.History().NextRedoTitle() : document.History().NextUndoTitle());
    // 무엇이 되돌아갔는지는 부른 쪽도 모른다. 사용자가 고친 것처럼 알린다.
    changes_.SetSource(AgentChangeByUser);
    const RemoteEditScope remote(document);
    const CommandHeader header = RemoteHeader(document);
    EditCommands& commands = editor_.levels->Commands();
    const CommandResult result = redo ? commands.Redo(header) : commands.Undo(header);
    if (!result.IsSuccess()) {
        WriteAgentCommandFailure(result, out);
        return false;
    }

    static_cast<void>(out.TryAppendFormat("{} \"{}\"\n", redo ? "redid" : "undid", title.View()));
    return true;
}

bool AgentTools::Assets(uint64, JsonValue arguments, StringBuilderBase& out) noexcept {
    if (editor_.assets == nullptr || !editor_.assets->IsOpen() || editor_.types == nullptr) {
        static_cast<void>(out.TryAppend("No project is open."));
        return false;
    }

    const AssetIndex& index = editor_.assets->Service().Index();
    const StringView query = TextArgument(arguments, "query");
    const StringView typeName = TextArgument(arguments, "type");
    const StringView folder = TextArgument(arguments, "folder");
    const usize limit =
        static_cast<usize>(NumberArgument(arguments, "limit", DefaultFindLimit, MaxLimit));
    usize found = 0;
    for (usize position = 0; position < index.Count(); ++position) {
        const AssetIndexEntry& entry = index.At(position);
        if ((!query.IsEmpty() && !entry.path.Contains(query)) ||
            (!folder.IsEmpty() && !entry.path.StartsWith(folder))) {
            continue;
        }

        const auto type = editor_.types->Acquire(entry.type);
        const StringView shown = type ? AgentTypeName(type.Value()) : StringView("?");
        if (!typeName.IsEmpty() && !shown.Contains(typeName)) {
            continue;
        }

        if (found++ < limit) {
            static_cast<void>(out.TryAppendFormat("{} {}\n", entry.path.View(), shown));
        }
    }

    if (found > limit) {
        static_cast<void>(out.TryAppendFormat("+{} more\n", found - limit));
    } else if (found == 0) {
        static_cast<void>(out.TryAppend("no matching asset\n"));
    }

    return true;
}

void AgentTools::PullLog() noexcept {
    if (editor_.log == nullptr) {
        return;
    }

    // 읽지 못하면 다음 호출이 이어서 읽는다.
    static_cast<void>(editor_.log->ReadSince(lastLog_, logEpoch_, log_));
    if (!log_.IsEmpty()) {
        lastLog_ = log_[log_.Size() - 1].sequence;
    }

    if (log_.Size() > MaxKeptLog) {
        static_cast<void>(log_.TryRemoveAt(0, log_.Size() - MaxKeptLog));
    }
}

bool AgentTools::ReadLog(uint64, JsonValue arguments, StringBuilderBase& out) noexcept {
    const StringView wanted = TextArgument(arguments, "level");
    const LogLevel minimum = wanted == "info"    ? LogLevel::Info
                             : wanted == "error" ? LogLevel::Error
                                                 : LogLevel::Warning;
    const uint64 since =
        static_cast<uint64>(NumberArgument(arguments, "since", 0, NumericLimits<int64>::Max()));
    const usize limit =
        static_cast<usize>(NumberArgument(arguments, "limit", DefaultLogLimit, MaxLimit));
    const auto matches = [&](const RingLogEntry& entry) noexcept {
        return entry.sequence > since && entry.level >= minimum;
    };

    usize total = 0;
    for (const RingLogEntry& entry : log_) {
        total += matches(entry) ? 1 : 0;
    }

    usize skipped = total > limit ? total - limit : 0;
    if (skipped != 0) {
        static_cast<void>(out.TryAppendFormat("{} older lines left out\n", skipped));
    }

    for (const RingLogEntry& entry : log_) {
        if (!matches(entry)) {
            continue;
        }

        if (skipped != 0) {
            --skipped;
            continue;
        }

        const StringView text = entry.message.View().LeftBytesAtCodePoint(MaxLogLineBytes);
        static_cast<void>(out.TryAppendFormat(
            "{} {} {}: {}{}\n", entry.sequence, LevelLetter(entry.level), entry.category.View(),
            text, text.ByteCount() < entry.message.ByteCount() ? "..." : ""));
    }

    if (total == 0) {
        static_cast<void>(out.TryAppend("no log lines\n"));
    }

    return true;
}

} // namespace rocks::editor
