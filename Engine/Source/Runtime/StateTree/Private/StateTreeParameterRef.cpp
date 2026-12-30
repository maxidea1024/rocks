#include <StateTree/StateTreeParameterRef.h>

namespace rocks {

namespace {

ValueKind StateTreeRefKindOf(StateTreeRefValueType type) noexcept {
    switch (type) {
    case StateTreeRefValueType::None:
        break;
    case StateTreeRefValueType::Bool:
        return ValueKind::Bool;
    case StateTreeRefValueType::UInt8:
        return ValueKind::UInt8;
    case StateTreeRefValueType::Int8:
        return ValueKind::Int8;
    case StateTreeRefValueType::Int16:
        return ValueKind::Int16;
    case StateTreeRefValueType::UInt16:
        return ValueKind::UInt16;
    case StateTreeRefValueType::Int32:
        return ValueKind::Int32;
    case StateTreeRefValueType::UInt32:
        return ValueKind::UInt32;
    case StateTreeRefValueType::Int64:
        return ValueKind::Int64;
    case StateTreeRefValueType::UInt64:
        return ValueKind::UInt64;
    case StateTreeRefValueType::Float32:
        return ValueKind::Float32;
    case StateTreeRefValueType::Float64:
        return ValueKind::Float64;
    case StateTreeRefValueType::Name:
        return ValueKind::Name;
    case StateTreeRefValueType::String:
        return ValueKind::Utf8String;
    case StateTreeRefValueType::Text:
        return ValueKind::Text;
    case StateTreeRefValueType::Enum:
        return ValueKind::Enum;
    case StateTreeRefValueType::Struct:
        return ValueKind::Struct;
    case StateTreeRefValueType::Object:
        return ValueKind::WeakObjectReference;
    case StateTreeRefValueType::SoftObject:
        return ValueKind::SoftObjectReference;
    case StateTreeRefValueType::Class:
        return ValueKind::ClassReference;
    }

    return ValueKind::Opaque;
}

} // namespace

StateTreePropertyRefType StateTreeParameterRef::Type() const noexcept {
    const ValueKind kind = StateTreeRefKindOf(valueType);
    if (kind == ValueKind::Opaque) {
        return StateTreePropertyRefType{};
    }

    return isArray ? StateTreePropertyRefType{ValueKind::Array, TypeId{}, kind, typeId}
                   : StateTreePropertyRefType{kind, typeId, ValueKind::Opaque, TypeId{}};
}

} // namespace rocks
