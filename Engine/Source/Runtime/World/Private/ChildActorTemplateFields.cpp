#include "ChildActorTemplateFields.h"

#include <ObjectSerialization/ObjectGraph.h>

namespace rocks::child_actor_template {

namespace {

// 값 종류를 묶음의 종류로 옮긴다. 담지 못하는 종류면 거짓이다.
bool BagTypeOf(const ValueType& value, PropertyBagPropertyType& type, TypeId& typeId) noexcept {
    typeId = TypeId{};
    switch (value.kind) {
    case ValueKind::Bool:
        type = PropertyBagPropertyType::Bool;
        return true;
    case ValueKind::UInt8:
        type = PropertyBagPropertyType::UInt8;
        return true;
    case ValueKind::UInt16:
        type = PropertyBagPropertyType::UInt16;
        return true;
    case ValueKind::UInt32:
        type = PropertyBagPropertyType::UInt32;
        return true;
    case ValueKind::UInt64:
        type = PropertyBagPropertyType::UInt64;
        return true;
    case ValueKind::Int8:
        type = PropertyBagPropertyType::Int8;
        return true;
    case ValueKind::Int16:
        type = PropertyBagPropertyType::Int16;
        return true;
    case ValueKind::Int32:
        type = PropertyBagPropertyType::Int32;
        return true;
    case ValueKind::Int64:
        type = PropertyBagPropertyType::Int64;
        return true;
    case ValueKind::Float32:
        type = PropertyBagPropertyType::Float32;
        return true;
    case ValueKind::Float64:
        type = PropertyBagPropertyType::Float64;
        return true;
    case ValueKind::Utf8String:
        type = PropertyBagPropertyType::String;
        return true;
    case ValueKind::Name:
        type = PropertyBagPropertyType::Name;
        return true;
    case ValueKind::Text:
        type = PropertyBagPropertyType::Text;
        return true;
    case ValueKind::Enum:
        type = PropertyBagPropertyType::Enum;
        typeId = value.type;
        return true;
    case ValueKind::Struct:
        type = PropertyBagPropertyType::Struct;
        typeId = value.type;
        return true;
    case ValueKind::SoftObjectReference:
        type = PropertyBagPropertyType::SoftObject;
        typeId = value.type;
        // Object 전체를 받는 참조는 묶음에 적을 대상 클래스가 없다.
        return typeId != TypeId{};
    case ValueKind::ClassReference:
        type = PropertyBagPropertyType::Class;
        typeId = value.type;
        return true;
    default:
        return false;
    }
}

} // namespace

StringView FieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

RecordLimits TemplateRecordLimits() noexcept {
    const ObjectGraphLimits graph;
    RecordLimits limits;
    limits.archive.maxTotalBytes = graph.maxBytes;
    limits.archive.maxValueBytes = graph.maxValueBytes;
    limits.archive.maxOperations = graph.maxWork;
    limits.archive.maxWork = graph.maxWork;
    return limits;
}

bool IsTemplateField(const TypeLease& lease, usize index) noexcept {
    const TypeSchema& schema = lease.Schema();
    const FieldSchema& field = schema.fields[index];
    if (field.kind == FieldKind::Event || HasFlag(field.flags, FieldFlags::Transient) ||
        HasFlag(field.flags, FieldFlags::DuplicateTransient) ||
        HasFlag(field.flags, FieldFlags::EditorOnly) || FieldName(field) == EntityField) {
        return false;
    }

    if (field.id == schema.subobjectListField || field.id == schema.subobjectRootField ||
        field.id == schema.subobjectAttachField) {
        return false;
    }

    for (const SubobjectSchema& subobject : schema.subobjects) {
        if (subobject.id == field.id) {
            return false;
        }
    }

    return true;
}

Result<bool> DescribeField(const FieldSchema& field, PropertyBagPropertyDesc& out) noexcept {
    ValueType value = field.value;
    out.container = PropertyBagContainerType::None;
    out.keyType = PropertyBagPropertyType::None;
    out.keyTypeId = TypeId{};
    switch (field.value.kind) {
    case ValueKind::Array:
        out.container = PropertyBagContainerType::Array;
        value = field.element;
        break;
    case ValueKind::Set:
        out.container = PropertyBagContainerType::Set;
        value = field.element;
        break;
    case ValueKind::Map:
        out.container = PropertyBagContainerType::Map;
        value = field.element;
        if (!BagTypeOf(field.key, out.keyType, out.keyTypeId)) {
            return Result<bool>::Success(false);
        }

        break;
    default:
        break;
    }

    if (!BagTypeOf(value, out.valueType, out.valueTypeId)) {
        return Result<bool>::Success(false);
    }

    out.id = field.id;
    if (auto named = out.name.TryAssign(FieldName(field)); !named) {
        return Result<bool>::Failure(named.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> MatchesField(Allocator& scratch, const FieldSchema& field,
                          const PropertyBagPropertyDesc& desc) noexcept {
    PropertyBagPropertyDesc current(scratch);
    auto described = DescribeField(field, current);
    if (!described || !described.Value()) {
        return described;
    }

    return Result<bool>::Success(
        current.id == desc.id && current.container == desc.container &&
        current.valueType == desc.valueType && current.valueTypeId == desc.valueTypeId &&
        current.keyType == desc.keyType && current.keyTypeId == desc.keyTypeId);
}

} // namespace rocks::child_actor_template
