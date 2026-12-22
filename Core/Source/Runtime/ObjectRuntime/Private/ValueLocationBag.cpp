#include "ValueLocationBag.h"

#include "ErasedContainerCopy.h"
#include "ValueLocationBuilder.h"
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/ClassRef.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBagLayout.h>
#include <Object/SoftObjectRef.h>
#include <Object/ValueCopy.h>
#include <Platform/Fatal.h>

// 묶음 root의 첫 경로 단계 풀기다(Docs/Design/StateTree 8.2절).
namespace rocks {

namespace {

// 배열 상자 하나의 원소 접근이다(ValueLocation의 배열 끝 값 정보와 원소 단계가 쓴다).
struct BagArrayAccess {
    ValueElementAddress element = nullptr;
    ValueArrayResize resize = nullptr;
    // 원소 값의 연산이다(형식 지움 enum 원소는 null — elementSlot으로 읽고 쓴다).
    const RuntimeValueOps* elementOps = nullptr;
    const ValueSlotAccess* elementSlot = nullptr;
};

void* ErasedArrayElementAddress(void* arrayValue, usize index) noexcept {
    detail::ErasedArray& array = *static_cast<detail::ErasedArray*>(arrayValue);
    if (index >= array.Size()) {
        return nullptr;
    }

    return array.IsStruct() ? array.StructAt(index) : array.EnumCellAt(index);
}

// 늘리다 실패하면 더한 원소를 지워 값을 그대로 둔다(ValueArrayResize 계약).
Result<void> ErasedArrayResize(void* arrayValue, usize count) noexcept {
    detail::ErasedArray& array = *static_cast<detail::ErasedArray*>(arrayValue);
    const usize before = array.Size();
    if (count > before) {
        if (auto reserved = array.Reserve(count); !reserved) {
            return reserved;
        }
    }

    while (array.Size() < count) {
        if (auto appended = array.AppendDefault(); !appended) {
            while (array.Size() > before) {
                array.RemoveAt(array.Size() - 1);
            }

            return appended;
        }
    }

    while (array.Size() > count) {
        array.RemoveAt(array.Size() - 1);
    }

    return Result<void>::Success();
}

// 생성 상자 Array<T>의 접근이다(2.3절 상자 표 — PropertyBagLayouts의 생성 배열 상자와 같은 T).
template <class T>
BagArrayAccess GeneratedArrayAccess() noexcept {
    BagArrayAccess access;
    access.element = [](void* arrayValue, usize index) noexcept -> void* {
        Array<T>& array = *static_cast<Array<T>*>(arrayValue);
        return index < array.Size() ? &array[index] : nullptr;
    };
    // 원소가 예외 없이 기본 생성되는 배열만 길이 함수를 준다(생성 멤버의 resize와 같은 조건 —
    // String·SoftObjectRef 원소는 allocator가 있어야 만들어진다).
    if constexpr (IsNothrowConstructibleV<T>) {
        access.resize = [](void* arrayValue, usize count) noexcept -> Result<void> {
            return static_cast<Array<T>*>(arrayValue)->TryResize(count);
        };
    }

    access.elementOps = &detail::ValueOpsOf<T>();
    return access;
}

BagArrayAccess GeneratedArrayAccessOf(ValueKind element) noexcept {
    switch (element) {
    case ValueKind::Bool:
        return GeneratedArrayAccess<bool>();
    case ValueKind::Int8:
        return GeneratedArrayAccess<int8>();
    case ValueKind::Int16:
        return GeneratedArrayAccess<int16>();
    case ValueKind::Int32:
        return GeneratedArrayAccess<int32>();
    case ValueKind::Int64:
        return GeneratedArrayAccess<int64>();
    case ValueKind::UInt8:
        return GeneratedArrayAccess<uint8>();
    case ValueKind::UInt16:
        return GeneratedArrayAccess<uint16>();
    case ValueKind::UInt32:
        return GeneratedArrayAccess<uint32>();
    case ValueKind::UInt64:
        return GeneratedArrayAccess<uint64>();
    case ValueKind::Float32:
        return GeneratedArrayAccess<float>();
    case ValueKind::Float64:
        return GeneratedArrayAccess<double>();
    case ValueKind::Utf8String:
        return GeneratedArrayAccess<String>();
    case ValueKind::Name:
        return GeneratedArrayAccess<Name>();
    case ValueKind::Text:
        return GeneratedArrayAccess<Text>();
    case ValueKind::SoftObjectReference:
        return GeneratedArrayAccess<SoftObjectRef<Object>>();
    case ValueKind::WeakObjectReference:
        return GeneratedArrayAccess<WeakObjectRef<Object>>();
    case ValueKind::ClassReference:
        return GeneratedArrayAccess<ClassRef<Object>>();
    default:
        platform::Fatal("PropertyBag generated array element kind has no value location");
    }
}

// enum 멤버(단일·원소)의 underlying 종류다(그 밖은 Opaque).
ValueKind EnumUnderlyingOf(const PropertyBagLayout& bag, usize member, ValueKind kind) noexcept {
    return kind == ValueKind::Enum ? bag.MemberTypeLease(member).Enum().underlying
                                   : ValueKind::Opaque;
}

BagArrayAccess ArrayAccessOf(const PropertyBagLayout& bag, usize member) noexcept {
    const ValueKind element = bag.MemberField(member).element.kind;
    if (element != ValueKind::Struct && element != ValueKind::Enum) {
        return GeneratedArrayAccessOf(element);
    }

    BagArrayAccess access;
    access.element = &ErasedArrayElementAddress;
    access.resize = &ErasedArrayResize;
    access.elementOps = bag.StructOps(member);
    if (element == ValueKind::Enum) {
        access.elementSlot = detail::EnumElementSlotAccess(EnumUnderlyingOf(bag, member, element));
    }

    return access;
}

Result<void> CopyErasedArrayBox(void* target, const void* source) noexcept {
    detail::ErasedArray& to = *static_cast<detail::ErasedArray*>(target);
    return detail::CopyErasedArrayValue(*static_cast<const detail::ErasedArray*>(source), to,
                                        to.Inner());
}

Result<void> CopyErasedMapBox(void* target, const void* source) noexcept {
    detail::ErasedMap& to = *static_cast<detail::ErasedMap*>(target);
    return detail::CopyErasedMapValue(*static_cast<const detail::ErasedMap*>(source), to,
                                      to.Shape().valueInner);
}

// 형식 지움 상자의 복사 함수다(생성 상자·단일 값은 null). 배치가 2.3절 상자 표대로 고른다.
ValueContainerCopy ErasedCopyOf(const FieldSchema& field) noexcept {
    const ValueKind element = field.element.kind;
    switch (field.value.kind) {
    case ValueKind::Array:
        return element == ValueKind::Struct || element == ValueKind::Enum ? &CopyErasedArrayBox
                                                                          : nullptr;
    case ValueKind::Set:
        return element == ValueKind::Name ? nullptr : &CopyErasedMapBox;
    case ValueKind::Map:
        return &CopyErasedMapBox;
    default:
        return nullptr;
    }
}

// 멤버 값이 칸 어디에 있는지다(8.2절 표).
ValueSlotPart SlotPartOf(const PropertyBagLayout& bag, usize member) noexcept {
    const ValueKind kind = bag.MemberType(member).kind;
    if (bag.IsBoxed(member) || kind == ValueKind::Struct) {
        return ValueSlotPart::Structure;
    }

    return kind == ValueKind::Utf8String ? ValueSlotPart::Text : ValueSlotPart::Slot;
}

// 칸 안에 주소가 있는 단일·컨테이너 멤버의 값 연산이다. struct 연산은 배치 소유이고(배치 lease가
// 붙잡는다) 그 밖은 정적 수명이다.
const RuntimeValueOps* AddressedOpsOf(const PropertyBagLayout& bag, usize member) noexcept {
    const detail::ErasedStructMember& stored = bag.StructLayout().Member(member);
    if (stored.box != nullptr) {
        return stored.box->slot->value;
    }

    return bag.MemberType(member).kind == ValueKind::Struct ? stored.inner
                                                            : &detail::ValueOpsOf<String>();
}

} // namespace

Result<void> ValueLocationBag::ResolveStep(const PropertyBagLayout& bag, const PathStep& step,
                                           bool last, ValueLocation& out, StructView& next,
                                           StepFailure& failure) noexcept {
    const usize member = bag.FindById(step.fieldId);
    if (member == PropertyBagLayout::NoProperty) {
        failure = StepFailure{PropertyPathError::UnknownField, 0};
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const FieldSchema& field = bag.MemberField(member);
    const bool element = step.selector == PathSelector::Index;
    if (element && field.value.kind != ValueKind::Array) {
        failure = StepFailure{PropertyPathError::NotArray, 0};
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const ValueType& value = element ? field.element : field.value;
    if (!last && value.kind != ValueKind::Struct) {
        failure = StepFailure{PropertyPathError::NotStruct, 1};
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ValueLocationStep memberStep;
    memberStep.kind = ValueLocationStepKind::RuntimeMember;
    memberStep.index = static_cast<uint32>(member);
    memberStep.slotPart = SlotPartOf(bag, member);
    ValueLocationBuilder::Push(out, memberStep);

    const bool array = field.value.kind == ValueKind::Array;
    const BagArrayAccess access = array ? ArrayAccessOf(bag, member) : BagArrayAccess{};
    if (element) {
        ValueLocationStep elementStep;
        elementStep.kind = ValueLocationStepKind::ArrayElement;
        elementStep.index = step.index;
        elementStep.element = access.element;
        ValueLocationBuilder::Push(out, elementStep);
    }

    if (!last) {
        next = bag.MemberTypeLease(member).Struct();
        return Result<void>::Success();
    }

    if (element) {
        ValueLocationBuilder::SetBagValue(out, value, access.elementOps, access.elementSlot);
        return Result<void>::Success();
    }

    if (memberStep.slotPart == ValueSlotPart::Slot) {
        const ValueSlotAccess* slot =
            detail::MemberValueSlotAccess(value.kind, EnumUnderlyingOf(bag, member, value.kind));
        if (slot == nullptr) {
            platform::Fatal("PropertyBag member kind has no slot access");
        }

        ValueLocationBuilder::SetBagValue(out, value, nullptr, slot);
        return Result<void>::Success();
    }

    ValueLocationBuilder::SetBagValue(out, value, AddressedOpsOf(bag, member), nullptr);
    ValueLocationBuilder::SetBagContainer(out, field, access.element, access.elementOps,
                                          access.elementSlot, access.resize, ErasedCopyOf(field));
    return Result<void>::Success();
}

} // namespace rocks
