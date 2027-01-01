#include "PlacedPrefabRules.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 스키마 필드의 실효 이름으로 ID를 찾는다. 생성 스키마라 늘 있다. 없으면 막기가 조용히 꺼지므로
// Fatal이다.
Guid RuleFieldId(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Placed prefab rules: a reflected field is missing from its schema");
}

const FieldSchema* FindRuleField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// object에서 Outer를 따라 처음 만나는 Actor다. 없으면 null이다.
ObjectHandle FindOwningActor(World& world, ObjectHandle object) noexcept {
    for (ObjectHandle at = object; !at.IsNull();) {
        if (const ObjectHandle actor = world.GetOwningActor(at); !actor.IsNull()) {
            return actor;
        }

        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    return ObjectHandle{};
}

// 이 형식의 값이 객체 참조를 담을 수 있는지다. 실행 중에 모양이 정해지는 값은 담는다고 본다.
bool MayRefer(TypeRegistry& types, const ValueType& value) noexcept {
    switch (value.kind) {
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
    case ValueKind::Opaque:
        return true;
    case ValueKind::Struct: {
        auto lease = types.AcquireValueType(value.type, TypeKind::Struct);
        if (!lease) {
            return true;
        }

        const StructView view = lease.Value().Struct();
        return view.IsEmpty() || view.ContainsStrongReference() || view.ContainsWeakReference() ||
               view.ContainsReferenceArray();
    }
    default:
        return false;
    }
}

bool MayRefer(TypeRegistry& types, const FieldSchema& field) noexcept {
    switch (field.value.kind) {
    case ValueKind::Array:
    case ValueKind::StaticArray:
    case ValueKind::Optional:
    case ValueKind::Set:
    case ValueKind::Map:
        return MayRefer(types, field.element);
    default:
        return MayRefer(types, field.value);
    }
}

struct OutsideSearch {
    const PlacedPrefabRules& rules;
    ObjectHandle object{};
    bool found = false;
};

Result<uint32> NoteTarget(ObjectHandle target, bool weak, void* user) noexcept {
    (void)weak;
    auto& search = *static_cast<OutsideSearch*>(user);
    search.found = search.found || search.rules.IsOutside(search.object, target);
    return Result<uint32>::Success(1);
}

} // namespace

CommandIssue PlacedPrefabRules::FieldIssue(ObjectHandle object,
                                           const EditQuery& query) const noexcept {
    // 필드 ID는 등록 표에 고정이라 한 번 찾는다.
    static const Guid label = RuleFieldId(GeneratedType<Actor>::Schema(), Actor::LabelFieldName);
    static const Guid folder =
        RuleFieldId(GeneratedType<Actor>::Schema(), Actor::FolderIdFieldName);
    static const Guid transform =
        RuleFieldId(GeneratedType<SceneComponent>::Schema(), "relativeTransform");
    const Guid& id = query.memberField;
    if (id == label || id == folder) {
        return CommandIssue::PlacedPrefabIdentity;
    }

    if (id == transform) {
        // 전에 저장된 override를 지울 길은 되돌리기뿐이라 받는다.
        return !HasEditKind(query.kind, EditChangeKind::ResetToDefault) && IsTopRoot(object)
                   ? CommandIssue::PlacedPrefabTransform
                   : CommandIssue::None;
    }

    World& world = prefabs_.GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), object);
    const FieldSchema* field = lease ? FindRuleField(lease.Value().Schema(), id) : nullptr;
    return field != nullptr && IsEventField(*field) ? CommandIssue::PlacedPrefabEvent
                                                    : CommandIssue::None;
}

bool PlacedPrefabRules::IsTopRoot(ObjectHandle object) const noexcept {
    World& world = prefabs_.GetWorld();
    const ObjectHandle actor = world.GetOwningActor(object);
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value() != object) {
        return false;
    }

    auto parent = world.With<SceneComponent>(
        object, [](SceneComponent& component) noexcept { return component.Parent(); });
    return !parent || parent.Value().IsNull();
}

bool PlacedPrefabRules::IsOutside(ObjectHandle object, ObjectHandle target) const noexcept {
    if (target.IsNull()) {
        return false;
    }

    World& world = prefabs_.GetWorld();
    const PrefabInstanceId own = prefabs_.InstanceOf(FindOwningActor(world, object));
    if (!own.IsValid() || target.registry != world.Objects().HandleDomain()) {
        return true;
    }

    const ObjectHandle actor = FindOwningActor(world, target);
    return actor.IsNull() || !(prefabs_.InstanceOf(actor) == own);
}

bool PlacedPrefabRules::MayHoldReference(ObjectHandle object,
                                         Span<const EditItem> items) const noexcept {
    World& world = prefabs_.GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return false;
    }

    for (const EditItem& item : items) {
        const FieldSchema* field =
            FindRuleField(lease.Value().Schema(), item.path.steps[0].fieldId);
        if (field != nullptr && MayRefer(world.Objects().Types(), *field)) {
            return true;
        }
    }

    return false;
}

bool PlacedPrefabRules::HoldsOutsideReference(ObjectHandle object,
                                              Span<const EditItem> items) const noexcept {
    World& world = prefabs_.GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return false;
    }

    // 쓴 필드만 저장 형식으로 적으며 참조를 본다.
    Array<Guid> skipped(prefabs_.GetAllocator());
    Result<void> listed = Result<void>::Success();
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        bool written = false;
        for (const EditItem& item : items) {
            written = written || item.path.steps[0].fieldId == field.id;
        }

        if (!written && listed) {
            listed = skipped.TryPushBack(field.id);
        }
    }

    auto found =
        listed ? FindOutside(object, skipped.View()) : Result<bool>::Failure(listed.Error());
    if (!found) {
        Log::Warning(LogEditorBackend,
                     "The references of an edited prefab instance could not be checked ({Error}); "
                     "saving the level refuses a reference to an object outside the instance",
                     ErrorCodeName(found.Error()));
    }

    return found && found.Value();
}

bool PlacedPrefabRules::HoldsOutsideReference(ObjectHandle object) const noexcept {
    auto found = FindOutside(object, {});
    return found && found.Value();
}

Result<bool> PlacedPrefabRules::FindOutside(ObjectHandle object,
                                            Span<const Guid> skipped) const noexcept {
    World& world = prefabs_.GetWorld();
    OutsideSearch search{*this, object};
    ObjectRecordReferences references;
    references.number = &NoteTarget;
    references.user = &search;
    ObjectRecordOptions options;
    options.skipFields = skipped;
    auto record = EncodeObjectRecord(prefabs_.GetAllocator(), world.Objects(), world.Access(),
                                     object, references, options);
    if (!record && !search.found) {
        return Result<bool>::Failure(record.Error());
    }

    return Result<bool>::Success(search.found);
}

} // namespace rocks::editor::detail
