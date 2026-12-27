#include "LevelScriptFields.h"

#include "LevelScriptSources.h"

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_fields_file {

namespace {

constexpr StringView AnyObjectName = "Object";

StringView FieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.Size() != 0 ? field.toolName : field.name;
    return StringView(name.Data(), name.Size());
}

bool IsEditableReference(const FieldSchema& field) noexcept {
    return (field.value.kind == ValueKind::ObjectReference ||
            field.value.kind == ValueKind::WeakObjectReference) &&
           (field.flags & static_cast<uint32>(FieldFlags::ReadOnly)) == 0 &&
           field.editor != nullptr && field.editor->exposure == EditExposure::Edit &&
           field.editor->scope != EditScope::Archetype;
}

Result<void> AddField(World& world, const FieldSchema& field,
                      Array<LevelScriptField>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    LevelScriptField found(allocator);
    if (auto named = found.name.TryAssign(FieldName(field)); !named) {
        return named;
    }

    Result<void> typed = Result<void>::Success();
    if (field.value.type == TypeId{}) {
        typed = found.type.TryAssign(AnyObjectName);
    } else {
        auto lease = world.Objects().Types().Acquire(field.value.type);
        typed = lease ? found.type.TryAssign(LevelScriptTypeName(lease.Value().Schema()))
                      : Result<void>::Failure(lease.Error());
    }

    return typed ? out.TryPushBack(Move(found)) : Move(typed);
}

} // namespace

} // namespace level_script_fields_file

using namespace level_script_fields_file;

const FieldSchema* FindLevelScriptField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (FieldName(field) == name) {
            return IsEditableReference(field) ? &field : nullptr;
        }
    }

    return nullptr;
}

Result<ObjectHandle> ReadLevelScriptField(World& world, ObjectHandle object, Guid field,
                                          Allocator& allocator) noexcept {
    const PathStep steps[] = {{field}};
    FieldValue value(allocator);
    auto read =
        PathRead(world.Objects(), world.Access(), object, PropertyPath{.steps = steps}, value);
    return read ? Result<ObjectHandle>::Success(value.reference)
                : Result<ObjectHandle>::Failure(read.Error());
}

Result<void> FindLevelScriptFieldsOf(World& world, ObjectHandle script, ObjectHandle actor,
                                     Array<LevelScriptField>& out) noexcept {
    out.Clear();
    auto lease = world.Objects().AcquireType(world.Access(), script);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!IsEditableReference(field)) {
            continue;
        }

        auto target = ReadLevelScriptField(world, script, field.id, out.GetAllocator());
        Result<void> added =
            target ? Result<void>::Success() : Result<void>::Failure(target.Error());
        if (target && target.Value() == actor) {
            added = AddField(world, field, out);
        }

        if (!added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
