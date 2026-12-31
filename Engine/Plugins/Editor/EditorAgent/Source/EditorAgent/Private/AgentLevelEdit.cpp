#include "AgentLevelEdit.h"

#include "AgentObjectText.h"
#include "AgentTypes.h"
#include "AgentValueWriter.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandScope.h>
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
                               AgentObjectIds& ids, const AssetIndex* assets) noexcept
    : allocator_(allocator), levels_(levels), world_(*levels.GetWorld()), ids_(ids),
      references_(allocator, world_, ids, assets) {
    header_.document = levels.Document()->Id();
    header_.origin = CommandOrigin::Remote;
}

bool AgentLevelEdit::Run(JsonValue arguments, StringBuilderBase& out) noexcept {
    const JsonValue operations = arguments.IsValid() ? arguments.Find("ops") : JsonValue();
    if (!operations.IsArray() || operations.Size() == 0 || operations.Size() > MaxOperations) {
        static_cast<void>(
            out.TryAppendFormat("ops must be a list of 1 to {} edits", MaxOperations));
        return false;
    }

    const JsonValue title = arguments.Find("title");
    const CommandResult begun = levels_.Commands().BeginTransaction(
        header_, title.IsString() ? title.GetString() : DefaultEditTitle);
    if (!begun.IsSuccess()) {
        WriteAgentCommandFailure(begun, out);
        return false;
    }

    header_.transactionId = begun.transactionId;
    AgentValueWriter writer(allocator_, world_, references_, levels_.Commands(), header_);
    StringBuilder<512> created(allocator_);
    StringBuilder<256> why(allocator_);
    usize failed = operations.Size();
    for (usize index = 0; index < operations.Size(); ++index) {
        const Operation operation{operations.At(index), writer, created, why};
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

    static_cast<void>(out.TryAppend(created.IsEmpty() ? StringView("ok\n") : created.View()));
    return true;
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
        object = number && number.Value() > 0 ? ids_.HandleOf(static_cast<uint32>(number.Value()))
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
    return operation.writer.Write(OwnerOf(operation.writer, object, path), path, value,
                                  operation.why);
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

    return Succeeded(operation,
                     levels_.StructureCommands().DestroyObjects(header_, objects.View()));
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
    if (parent.IsValid() && !Attach(operation, object, parent, true)) {
        return false;
    }

    const JsonValue label = operation.json.Find("label");
    if (label.IsValid() &&
        !operation.writer.Write(object, Actor::LabelFieldName, label, operation.why)) {
        return false;
    }

    return Set(operation, object);
}

} // namespace rocks::editor
