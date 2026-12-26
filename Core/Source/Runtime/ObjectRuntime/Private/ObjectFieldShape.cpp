#include <Object/ObjectFieldShape.h>

#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

namespace rocks {

namespace {

bool SameValue(const ValueType& left, const ValueType& right) noexcept {
    return left.kind == right.kind && left.type == right.type;
}

} // namespace

ObjectFieldShape ObjectFieldShape::Of(const TypeLease& type, usize field) noexcept {
    ObjectFieldShape shape;
    // FieldEnum이 범위를 본다.
    if (const EnumSchema* const enumeration = type.FieldEnum(field); enumeration != nullptr) {
        shape.underlying = enumeration->underlying;
    }

    const FieldSchema& schema = type.Schema().fields[field];
    shape.value = schema.value;
    shape.element = schema.element;
    shape.key = schema.key;
    shape.maxElements = schema.maxElements;
    if (const RuntimeFieldOps* const ops = type.FieldOps(field); ops != nullptr) {
        shape.valueNativeType = ops->valueNativeType;
        shape.keyNativeType = ops->keyNativeType;
        shape.box = ops->external != nullptr ? ops->external->member : nullptr;
    }

    return shape;
}

bool ObjectFieldShape::Matches(const ObjectFieldShape& other) const noexcept {
    return SameValue(value, other.value) && SameValue(element, other.element) &&
           SameValue(key, other.key) && maxElements == other.maxElements &&
           underlying == other.underlying && valueNativeType == other.valueNativeType &&
           keyNativeType == other.keyNativeType && box == other.box;
}

} // namespace rocks
