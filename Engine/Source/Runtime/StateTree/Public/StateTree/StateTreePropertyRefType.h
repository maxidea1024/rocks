#pragma once

#include <Meta/TypeSchema.h>
#include <Object/FunctionCall.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/ValueCopy.h>

namespace rocks {

class ValueLocation;

// property ref가 받는 값 형식 하나다(UE RefType 메타의 항목 하나 — Docs/Design/StateTree 8.7절).
// kind가 Array면 element·elementTarget이 원소 형식이고 target은 비어 있다. 그 밖에는 element가
// Opaque다. target은 enum·struct면 그 형식, 참조면 대상 클래스(Object 대상은 빈 값)다.
struct ROCKS_STATETREE_API StateTreePropertyRefType {
    ValueKind kind = ValueKind::Opaque;
    TypeId target{};
    ValueKind element = ValueKind::Opaque;
    TypeId elementTarget{};

    // 끝 값을 가리키는 property ref의 형식이다. struct 통째는 어느 ref도 받지 않는다(빈 형식).
    static StateTreePropertyRefType Of(const ValueLocation& location) noexcept;

    friend constexpr bool operator==(const StateTreePropertyRefType&,
                                     const StateTreePropertyRefType&) noexcept = default;
};

namespace detail {

// property ref가 가리킬 수 있는 단일 값 종류인지다(UE가 받는 형식 — 컨테이너·InstancedStruct·묶음·
// 강한 참조는 아니다).
constexpr bool StateTreeCanReferenceKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::Digest256:
    case ValueKind::Name:
    case ValueKind::Utf8String:
    case ValueKind::Text:
    case ValueKind::Enum:
    case ValueKind::Struct:
    case ValueKind::WeakObjectReference:
    case ValueKind::SoftObjectReference:
    case ValueKind::ClassReference:
        return true;
    default:
        return false;
    }
}

// C++ 형식 T의 property ref 형식이다. T가 받지 않는 형식이면 컴파일 오류다. enum·struct·참조 대상
// 클래스는 MetaCompiler 생성 헤더가 보여야 한다.
template <class T>
constexpr StateTreePropertyRefType StateTreePropertyRefTypeOf() noexcept {
    static_assert(ValueCopy<T>::Supported, "A property reference value must be copyable");
    if constexpr (ArrayField<T>::Supported) {
        using Element = typename ArrayField<T>::Element;
        constexpr ValueType element = BindingValueTypeOf<Element>();
        static_assert(!ArrayField<T>::Registry && StateTreeCanReferenceKind(element.kind),
                      "A property reference can't hold an array of this element type");
        return StateTreePropertyRefType{ValueKind::Array, TypeId{}, element.kind, element.type};
    } else {
        constexpr ValueType value = BindingValueTypeOf<T>();
        static_assert(StateTreeCanReferenceKind(value.kind),
                      "A property reference can't hold this type");
        return StateTreePropertyRefType{value.kind, value.type, ValueKind::Opaque, TypeId{}};
    }
}

} // namespace detail

} // namespace rocks
