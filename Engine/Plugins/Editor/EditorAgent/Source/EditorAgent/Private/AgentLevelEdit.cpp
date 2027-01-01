#include "AgentLevelEdit.h"

#include "AgentObjectText.h"
#include "AgentTypes.h"
#include "AgentValueReader.h"
#include "AgentValueWriter.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Transactions/StepClaim.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

namespace {

constexpr StringView DefaultEditTitle = "Agent Edit";
// 한 번에 받는 고치기 수다. 게임 스레드가 그동안 멈춘다.
constexpr usize MaxOperations = 500;
// 모르는 타입 이름에 견줄 이름을 몇 개 알려 줄지다.
constexpr usize SuggestedTypes = 8;
// 바뀐 값을 보일 글의 상한이다.
constexpr usize MaxShownValueBytes = 160;

// 자주 쓰는 배치 값의 짧은 이름이다.
struct PlacementField {
    StringView key;
    StringView path;
};

constexpr PlacementField PlacementFields[] = {
    {"at", "relativeTransform.translation"},
    {"rot", "relativeTransform.rotation"},
    {"scale", "relativeTransform.scale"},
};

} // namespace

AgentLevelEdit::AgentLevelEdit(Allocator& allocator, EditorLevelSession& levels,
                               AgentObjectIds& ids, const AssetIndex* assets,
                               const AgentLevelView& view) noexcept
    : allocator_(allocator), levels_(levels), world_(*levels.GetWorld()), ids_(ids),
      references_(allocator, world_, ids, assets), view_(view), made_(allocator) {
    header_.document = levels.Document()->Id();
    header_.origin = CommandOrigin::Remote;
}

bool AgentLevelEdit::Run(JsonValue arguments, AgentLevelEditRecord& record,
                         StringBuilderBase& out) noexcept {
    const JsonValue operations = arguments.IsValid() ? arguments.Find("ops") : JsonValue();
    if (!operations.IsArray() || operations.Size() == 0 || operations.Size() > MaxOperations) {
        static_cast<void>(
            out.TryAppendFormat("ops must be a list of 1 to {} edits", MaxOperations));
        return false;
    }

    const JsonValue title = arguments.Find("title");
    const StringView named = title.IsString() && !title.GetString().TrimAscii().IsEmpty()
                                 ? title.GetString().TrimAscii()
                                 : DefaultEditTitle;
    const CommandResult begun = levels_.Commands().BeginTransaction(header_, named);
    if (!begun.IsSuccess()) {
        WriteAgentCommandFailure(begun, out);
        return false;
    }

    header_.transactionId = begun.transactionId;
    AgentValueWriter writer(allocator_, world_, references_, levels_.Commands(), header_);
    AgentValueReader reader(allocator_, world_, references_);
    AgentLevelEditRecord noted(allocator_);
    StringBuilder<512> created(allocator_);
    StringBuilder<256> why(allocator_);
    usize failed = operations.Size();
    for (usize index = 0; index < operations.Size(); ++index) {
        const Operation operation{operations.At(index), writer, reader, noted, created, why};
        if (!operation.json.IsObject()) {
            why.Append("expected an object");
        }

        if (!operation.json.IsObject() || !RunOne(operation)) {
            failed = index;
            break;
        }
    }

    CommandResult last = begun;
    if (failed != operations.Size()) {
        // 범위를 취소하게 한다.
        last.status = CommandStatus::Rejected;
    }

    const CommandResult finished = FinishCommandScope(
        levels_.Commands(), header_.document, begun.transactionId, last, "apply agent edits");
    header_.transactionId = 0;
    if (failed != operations.Size()) {
        static_cast<void>(
            out.TryAppendFormat("ops[{}] failed, nothing was changed. {}", failed, why.View()));
        return false;
    }

    if (!finished.IsSuccess()) {
        WriteAgentCommandFailure(finished, out);
        return false;
    }

    noted.transaction = begun.transactionId;
    // 제목이 없어도 되돌릴 수는 있다.
    static_cast<void>(noted.title.TryAssign(named));
    record = Move(noted);
    static_cast<void>(out.TryAppend(created.IsEmpty() ? StringView("ok\n") : created.View()));
    return true;
}

bool AgentLevelEdit::ReadShown(const Operation& operation, ObjectHandle object, StringView path,
                               String& out) noexcept {
    out.Clear();
    StringBuilder<256> line(allocator_);
    if (!operation.reader.WritePath(object, path, line) || line.HasFailed()) {
        return false;
    }

    // " 경로 값\n" 꼴이다(AgentValueReader).
    const StringView text = line.View().TrimAscii();
    const usize space = text.Find(" ");
    if (space == IndexNone) {
        return false;
    }

    const StringView value = text.SliceBytes(space + 1, text.ByteCount() - space - 1);
    const StringView shown = value.LeftBytesAtCodePoint(MaxShownValueBytes);
    return out.TryAssign(shown) &&
           (shown.ByteCount() == value.ByteCount() || out.TryAppend("\xE2\x80\xA6"));
}

AgentLevelChange* AgentLevelEdit::Note(const Operation& operation, AgentLevelChangeKind kind,
                                       ObjectHandle object) noexcept {
    AgentLevelEditRecord& record = operation.record;
    if (record.changes.Size() >= AgentLevelEditRecord::MaxChanges) {
        ++record.more;
        return nullptr;
    }

    const auto owner = world_.With<Component>(
        object, [](Component& component) noexcept { return component.GetOwner(); });
    const ObjectHandle actor = owner ? owner.Value() : object;
    AgentLevelChange change(allocator_);
    change.kind = kind;
    change.actor = AgentActorId(world_, ids_, actor);
    change.object = owner ? ids_.IdOf(object) : change.actor;
    change.target = object;
    if (kind == AgentLevelChangeKind::Attached) {
        // Actor를 옮기면 그 루트가 붙는다.
        change.target = RootOf(object);
        change.slot = AttachmentClaimField;
    }

    StringBuilder<128> type(allocator_);
    WriteAgentTypeName(world_, object, type);
    Result<void> written = change.type.TryAssign(type.View());
    static_cast<void>(world_.With<Actor>(actor, [&](Actor& value) noexcept {
        if (written) {
            written = change.name.TryAssign(value.Label());
        }
    }));
    if (written && owner) {
        written = world_.Objects().GetName(world_.Access(), object, change.part);
    }

    if (!written || !record.changes.TryPushBack(Move(change))) {
        ++record.more;
        return nullptr;
    }

    return &record.changes.Last();
}

void AgentLevelEdit::NoteValue(const Operation& operation, ObjectHandle object, StringView path,
                               String&& before) noexcept {
    String after(allocator_);
    static_cast<void>(ReadShown(operation, object, path, after));
    if (before.View() == after.View()) {
        return;
    }

    const uint32 id = world_.GetOwningActor(object).IsNull() ? AgentActorId(world_, ids_, object)
                                                             : ids_.IdOf(object);
    for (AgentLevelChange& known : operation.record.changes) {
        if (known.kind == AgentLevelChangeKind::Edited && known.object == id &&
            EqualsIgnoringAsciiCase(known.field.View(), path)) {
            known.after = Move(after);
            return;
        }
    }

    AgentLevelChange* change = Note(operation, AgentLevelChangeKind::Edited, object);
    if (change != nullptr && change->field.TryAssign(path)) {
        PropertyPathBuffer steps;
        if (ParsePropertyPath(world_.Objects(), world_.Access(), object, path, steps)) {
            change->slot = steps.View().steps[0].fieldId;
        }

        change->before = Move(before);
        change->after = Move(after);
    }
}

bool AgentLevelEdit::Succeeded(const Operation& operation, const CommandResult& result) noexcept {
    if (result.IsSuccess()) {
        return true;
    }

    WriteAgentCommandFailure(result, operation.why);
    return false;
}

ObjectHandle AgentLevelEdit::ObjectOf(const Operation& operation, JsonValue id) noexcept {
    ObjectHandle object;
    if (id.IsNumber()) {
        const auto number = id.TryGetInt64();
        object = number && number.Value() > 0
                     ? ids_.ObjectOf(static_cast<uint32>(number.Value()), world_)
                     : ObjectHandle{};
    } else if (id.IsString()) {
        object = references_.ObjectOf(id.GetString());
    } else {
        operation.why.Append("an object ID is missing");
        return {};
    }

    if (object.IsNull() || !world_.Objects().AcquireType(world_.Access(), object)) {
        operation.why.Append("object ");
        operation.why.Append(id.IsString() ? id.GetString() : id.RawNumber());
        operation.why.Append(" does not exist");
        return {};
    }

    return object;
}

ObjectHandle AgentLevelEdit::RootOf(ObjectHandle object) noexcept {
    const auto root =
        world_.With<Actor>(object, [](Actor& actor) noexcept { return actor.RootComponent(); });
    return root ? root.Value() : object;
}

ObjectHandle AgentLevelEdit::OwnerOf(AgentValueWriter& writer, ObjectHandle object,
                                     StringView path) noexcept {
    if (writer.HasPath(object, path)) {
        return object;
    }

    const ObjectHandle root = RootOf(object);
    if (!root.IsNull() && writer.HasPath(root, path)) {
        return root;
    }

    Array<ObjectHandle> components(allocator_);
    const auto listed = world_.With<Actor>(object, [&](Actor& actor) noexcept {
        static_cast<void>(components.TryAppend(actor.Components()));
    });
    if (listed) {
        for (const ObjectHandle component : components) {
            if (writer.HasPath(component, path)) {
                return component;
            }
        }
    }

    // 없는 필드라는 진단은 object로 낸다.
    return object;
}

bool AgentLevelEdit::WriteValue(const Operation& operation, ObjectHandle object, StringView path,
                                JsonValue value) noexcept {
    const ObjectHandle owner = OwnerOf(operation.writer, object, path);
    for (const ObjectHandle made : made_) {
        if (made == object || made == owner) {
            // 새로 만든 것은 통째로 새 것이다.
            return operation.writer.Write(owner, path, value, operation.why);
        }
    }

    String before(allocator_);
    static_cast<void>(ReadShown(operation, owner, path, before));
    if (view_.changes != nullptr &&
        view_.changes->IsEditedSince(view_.cursor, view_.reader, owner, path)) {
        operation.why.AppendFormat("{} was changed after your last call and is now {}. Send the "
                                   "edit again if you still want it",
                                   path, before.View());
        return false;
    }

    if (!operation.writer.Write(owner, path, value, operation.why)) {
        return false;
    }

    NoteValue(operation, owner, path, Move(before));
    return true;
}

bool AgentLevelEdit::Set(const Operation& operation, ObjectHandle object) noexcept {
    for (const PlacementField& field : PlacementFields) {
        const JsonValue value = operation.json.Find(field.key);
        if (value.IsValid() && !WriteValue(operation, object, field.path, value)) {
            return false;
        }
    }

    const JsonValue values = operation.json.Find("values");
    if (values.IsValid() && !values.IsObject()) {
        operation.why.Append("values must be an object of field paths");
        return false;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        if (!WriteValue(operation, object, values.KeyAt(index), values.ValueAt(index))) {
            return false;
        }
    }

    return true;
}

bool AgentLevelEdit::FindType(const Operation& operation, TypeId base, TypeId& type) noexcept {
    const JsonValue name = operation.json.Find("type");
    if (!name.IsString()) {
        operation.why.Append("type is missing");
        return false;
    }

    const StringView text = name.GetString();
    TypeRegistry& types = world_.Objects().Types();
    const auto found = types.AcquireByToolName(Span<const char>(text.Data(), text.ByteCount()));
    if (found && IsAgentCreatable(found.Value(), base)) {
        type = found.Value().Id();
        return true;
    }

    operation.why.AppendFormat("{} is not a type that can be created. ", text);
    StringBuilder<256> similar(allocator_);
    if (WriteAgentTypes(types, base, text, SuggestedTypes, similar) != 0) {
        operation.why.AppendFormat("Similar: {}", similar.View());
    } else {
        operation.why.Append("Search with find{types}");
    }

    return false;
}

bool AgentLevelEdit::SetSpawnedLabel(const Operation& operation, ObjectHandle actor,
                                     StringView base) noexcept {
    // 자기 이름과는 겹치지 않으므로 자신을 뺀다.
    FieldValue label(allocator_);
    label.kind = ValueKind::Utf8String;
    PropertyPathBuffer path;
    if (!MakeUniqueActorLabel(world_, base, actor, label.string) ||
        !ParsePropertyPath(world_.Objects(), world_.Access(), actor, Actor::LabelFieldName, path)) {
        operation.why.Append("the label is empty or too long");
        return false;
    }

    return Succeeded(operation,
                     levels_.Commands().SetProperty(header_, Span<const ObjectHandle>(&actor, 1),
                                                    path.View(), label));
}

bool AgentLevelEdit::Spawn(const Operation& operation) noexcept {
    TypeId type;
    if (!FindType(operation, ObjectTypeIdOf<Actor>(), type)) {
        return false;
    }

    WorldCommands& structure = levels_.StructureCommands();
    const CommandResult spawned =
        structure.SpawnActor(header_, type, SpawnParams::At(Transform{}, levels_.Level()), false);
    if (!Succeeded(operation, spawned)) {
        return false;
    }

    const ObjectHandle actor = spawned.created;
    if (!made_.TryPushBack(actor)) {
        operation.why.Append("out of memory");
        return false;
    }

    // 빈 Actor는 자리를 가지도록 루트를 함께 만든다(배치 패널과 같다).
    if (type == ObjectTypeIdOf<Actor>() &&
        !Succeeded(operation,
                   structure.AddComponent(header_, actor, ObjectTypeIdOf<SceneComponent>()))) {
        return false;
    }

    const JsonValue label = operation.json.Find("label");
    const StringView base =
        label.IsString() ? label.GetString() : operation.json.Find("type").GetString();
    if (!SetSpawnedLabel(operation, actor, base) || !Set(operation, actor)) {
        return false;
    }

    const JsonValue parent = operation.json.Find("parent");
    if (parent.IsValid() && !Attach(operation, actor, parent, false)) {
        return false;
    }

    const JsonValue alias = operation.json.Find("as");
    if (alias.IsString() && !references_.AddAlias(alias.GetString(), actor)) {
        operation.why.Append("out of memory");
        return false;
    }

    static_cast<void>(Note(operation, AgentLevelChangeKind::Created, actor));
    operation.out.Append("created ");
    WriteAgentActorLine(world_, ids_, actor, operation.out);
    operation.out.Append("\n");
    return true;
}

bool AgentLevelEdit::AddComponent(const Operation& operation) noexcept {
    const ObjectHandle actor = ObjectOf(operation, operation.json.Find("id"));
    TypeId type;
    ObjectHandle parent;
    if (actor.IsNull() || !FindType(operation, ObjectTypeIdOf<Component>(), type) ||
        !FindAddParent(operation, actor, parent)) {
        return false;
    }

    const JsonValue label = operation.json.Find("label");
    const StringView name = label.IsString() ? label.GetString() : StringView();
    if (label.IsValid() && (name.IsEmpty() || name.ByteCount() > Component::MaxLabelBytes)) {
        operation.why.Append("the label is empty or too long");
        return false;
    }

    const CommandResult added = ComponentActions::AddWithin(
        ComponentEditTarget{.allocator = &allocator_,
                            .world = &world_,
                            .document = levels_.Document(),
                            .commands = &levels_.Commands(),
                            .structure = &levels_.StructureCommands(),
                            .selects = false},
        header_, ComponentAddRequest{.actor = actor, .type = type, .parent = parent, .name = name});
    if (!Succeeded(operation, added)) {
        return false;
    }

    if (!made_.TryPushBack(added.created)) {
        operation.why.Append("out of memory");
        return false;
    }

    // at·rot·scale은 부모 기준이므로 붙인 뒤에 쓴다.
    if (!parent.IsNull() && !IsSceneComponent(added.created)) {
        operation.why.Append("this component has no place in the scene, so it takes no parent");
        return false;
    }

    if (!Set(operation, added.created)) {
        return false;
    }

    const JsonValue alias = operation.json.Find("as");
    if (alias.IsString() && !references_.AddAlias(alias.GetString(), added.created)) {
        operation.why.Append("out of memory");
        return false;
    }

    static_cast<void>(Note(operation, AgentLevelChangeKind::Created, added.created));
    operation.out.AppendFormat("created #{} ", ids_.IdOf(added.created));
    WriteAgentName(world_, added.created, operation.out);
    operation.out.Append("\n");
    return true;
}

bool AgentLevelEdit::IsSceneComponent(ObjectHandle object) noexcept {
    return static_cast<bool>(world_.With<SceneComponent>(object, [](SceneComponent&) noexcept {}));
}

bool AgentLevelEdit::FindAddParent(const Operation& operation, ObjectHandle actor,
                                   ObjectHandle& parent) noexcept {
    parent = {};
    const JsonValue given = operation.json.Find("parent");
    if (!given.IsValid() || given.IsNull()) {
        return true;
    }

    const ObjectHandle found = ObjectOf(operation, given);
    if (found.IsNull()) {
        return false;
    }

    // Actor 자신은 그 루트다. 루트가 아직 없으면 새 컴포넌트가 루트가 된다.
    if (found == actor) {
        return true;
    }

    if (world_.GetOwningActor(found) != actor || !IsSceneComponent(found)) {
        operation.why.Append("parent must be the actor or a scene component of the same actor");
        return false;
    }

    parent = found;
    return true;
}

bool AgentLevelEdit::Delete(const Operation& operation) noexcept {
    const JsonValue ids = operation.json.Find("ids");
    Array<ObjectHandle> objects(allocator_);
    const usize count = ids.IsArray() ? ids.Size() : 1;
    for (usize index = 0; index < count; ++index) {
        const ObjectHandle object =
            ObjectOf(operation, ids.IsArray() ? ids.At(index) : operation.json.Find("id"));
        if (object.IsNull()) {
            return false;
        }

        if (!objects.TryPushBack(object)) {
            operation.why.Append("out of memory");
            return false;
        }
    }

    // 지운 뒤에는 이름을 읽지 못한다.
    const usize noted = operation.record.changes.Size();
    for (const ObjectHandle object : objects) {
        static_cast<void>(Note(operation, AgentLevelChangeKind::Deleted, object));
    }

    if (Succeeded(operation, levels_.StructureCommands().DestroyObjects(header_, objects.View()))) {
        return true;
    }

    while (operation.record.changes.Size() > noted) {
        static_cast<void>(operation.record.changes.TryPopBack());
    }

    return false;
}

bool AgentLevelEdit::Attach(const Operation& operation, ObjectHandle child, JsonValue parent,
                            bool keepWorld) noexcept {
    WorldCommands& structure = levels_.StructureCommands();
    if (parent.IsNull()) {
        return Succeeded(operation, structure.Detach(header_, RootOf(child)));
    }

    const ObjectHandle target = ObjectOf(operation, parent);
    if (target.IsNull()) {
        return false;
    }

    return Succeeded(operation,
                     structure.Attach(header_, RootOf(child), RootOf(target),
                                      keepWorld ? AttachmentRules::KeepWorldTransform()
                                                : AttachmentRules::KeepRelativeTransform()));
}

bool AgentLevelEdit::RunOne(const Operation& operation) noexcept {
    const JsonValue kind = operation.json.Find("op");
    const StringView name = kind.IsString() ? kind.GetString() : StringView("set");
    if (name == "spawn") {
        return Spawn(operation);
    }

    if (name == "add") {
        return AddComponent(operation);
    }

    if (name == "delete") {
        return Delete(operation);
    }

    if (name != "set") {
        operation.why.AppendFormat("unknown op {}; use set, spawn, add or delete", name);
        return false;
    }

    const ObjectHandle object = ObjectOf(operation, operation.json.Find("id"));
    if (object.IsNull()) {
        return false;
    }

    // 부모부터 바꾼다. at·rot·scale은 새 부모 기준이다.
    const JsonValue parent = operation.json.Find("parent");
    if (parent.IsValid()) {
        if (!Attach(operation, object, parent, true)) {
            return false;
        }

        static_cast<void>(Note(operation, AgentLevelChangeKind::Attached, object));
    }

    const JsonValue label = operation.json.Find("label");
    if (label.IsValid() && !WriteValue(operation, object, Actor::LabelFieldName, label)) {
        return false;
    }

    return Set(operation, object);
}

} // namespace rocks::editor
