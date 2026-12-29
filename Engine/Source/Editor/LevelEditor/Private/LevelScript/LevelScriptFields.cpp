#include "LevelScriptFields.h"

#include "LevelScriptSources.h"

#include <Core/Move.h>
#include <EditorBackend/ObjectGone.h>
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

// script의 클래스에서 기반으로 올라가며 처음 만나는 C++ 클래스다.
Result<TypeLease> AcquireNativeClass(World& world, ObjectHandle script) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), script);
    while (lease && IsSparksClassName(LevelScriptTypeName(lease.Value().Schema()))) {
        lease = world.Objects().Types().Acquire(lease.Value().Schema().baseType);
    }

    return lease;
}

bool HasField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return true;
        }
    }

    return false;
}

Result<void> AddField(World& world, const FieldSchema& field, bool isNative,
                      Array<LevelScriptField>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    LevelScriptField found(allocator);
    found.isNative = isNative;
    // C++ 필드는 첫 글자만 대문자로 바꾼다.
    const StringView name = FieldName(field);
    const usize raised = isNative ? 1 : 0;
    auto named = found.name.TryAssign(name.SliceBytes(0, raised));
    if (named) {
        found.name.ToUpperAscii();
        named = found.name.TryAppend(name.SliceBytes(raised, name.ByteCount() - raised));
    }

    if (!named) {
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

Result<bool> HasNativeLevelScriptField(World& world, ObjectHandle script,
                                       StringView name) noexcept {
    auto native = AcquireNativeClass(world, script);
    if (!native) {
        return Result<bool>::Failure(native.Error());
    }

    for (const FieldSchema& field : native.Value().Schema().fields) {
        if (EqualsIgnoringAsciiCase(FieldName(field), name)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

const FieldSchema* FindLevelScriptField(const TypeSchema& schema, StringView name,
                                        bool* exists) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (FieldName(field) == name) {
            if (exists != nullptr) {
                *exists = true;
            }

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
    if (!read) {
        return Result<ObjectHandle>::Failure(read.Error());
    }

    // 약한 참조에는 지운 객체의 handle이 남는다.
    const bool isGone = IsObjectGone(world.Objects(), world.Access(), value.reference);
    return Result<ObjectHandle>::Success(isGone ? ObjectHandle{} : value.reference);
}

Result<void> FindLevelScriptFieldsOf(World& world, ObjectHandle script, ObjectHandle actor,
                                     Array<LevelScriptField>& out) noexcept {
    out.Clear();
    auto lease = world.Objects().AcquireType(world.Access(), script);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto native = AcquireNativeClass(world, script);
    if (!native) {
        return Result<void>::Failure(native.Error());
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!IsEditableReference(field)) {
            continue;
        }

        auto target = ReadLevelScriptField(world, script, field.id, out.GetAllocator());
        Result<void> added =
            target ? Result<void>::Success() : Result<void>::Failure(target.Error());
        if (target && target.Value() == actor) {
            added = AddField(world, field, HasField(native.Value().Schema(), field.id), out);
        }

        if (!added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
