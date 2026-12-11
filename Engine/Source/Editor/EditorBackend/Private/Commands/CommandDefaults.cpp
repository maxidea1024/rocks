#include "CommandDefaults.h"

#include <Object/PathKey.h>
#include <Object/TypeLease.h>

namespace rocks::editor {

Result<int64> DefaultEnumValue(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Enum);
    if (!lease) {
        return Result<int64>::Failure(lease.Error());
    }

    const EnumSchema& schema = lease.Value().Enum();
    if ((schema.flags & static_cast<uint32>(EnumFlags::Flags)) != 0) {
        return Result<int64>::Success(0);
    }

    for (const EnumeratorSchema& enumerator : schema.values) {
        if (enumerator.value == 0) {
            return Result<int64>::Success(0);
        }
    }

    if (schema.values.IsEmpty()) {
        return Result<int64>::Failure(ErrorCode::NotFound);
    }

    return Result<int64>::Success(schema.values[0].value);
}

Result<void> MakeDefaultValue(TypeRegistry& types, ValueType type, FieldValue& out) noexcept {
    out.kind = type.kind;
    out.present = true;
    if (type.kind != ValueKind::Enum) {
        return Result<void>::Success();
    }

    auto value = DefaultEnumValue(types, type.type);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out.type = type.type;
    out.signedInteger = value.Value();
    return Result<void>::Success();
}

Result<void> AppendDefaultKey(TypeRegistry& types, ValueType type, Array<uint8>& out) noexcept {
    PathKeyValue key;
    key.kind = type.kind;
    if (type.kind == ValueKind::Enum) {
        auto value = DefaultEnumValue(types, type.type);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        key.signedInteger = value.Value();
    }

    return AppendPathKey(key, out);
}

PropertyPath IndexPath(PropertyPath container, uint32 index, PathStep* steps) noexcept {
    const usize count = container.steps.Size();
    for (usize step = 0; step < count; ++step) {
        steps[step] = container.steps[step];
    }

    steps[count - 1].selector = PathSelector::Index;
    steps[count - 1].index = index;
    return PropertyPath{Span<const PathStep>(steps, count), container.keys};
}

PropertyPath FieldPath(PropertyPath path, PathStep* steps) noexcept {
    const PropertyPath field = IndexPath(path, 0, steps);
    steps[path.steps.Size() - 1].selector = PathSelector::None;
    return field;
}

} // namespace rocks::editor
