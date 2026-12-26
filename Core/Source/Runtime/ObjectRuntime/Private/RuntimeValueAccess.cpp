#include "RuntimeValueAccess.h"

#include "ErasedContainerCopy.h"
#include <Core/Text/String.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSlotAccess.h>

// 생성 주소 함수가 없는 값의 값 자리 표다(Docs/Design/StateTree 8.2·13.2절).
namespace rocks::detail {

namespace {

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

ValueKind UnderlyingOf(const EnumSchema* enumeration) noexcept {
    return enumeration != nullptr ? enumeration->underlying : ValueKind::Opaque;
}

} // namespace

bool DescribeBoxValue(const RuntimeExternalFieldOps& box, const FieldSchema& field,
                      const EnumSchema* enumeration, RuntimeValueAccess& out) noexcept {
    out = RuntimeValueAccess{};
    if (box.member != nullptr) {
        out.ops = *box.member;
        return true;
    }

    // 형식 지움 상자의 종류는 진입 함수가 정한다(MakeErased*ExternalFieldOps).
    if (box.enter == &PathEnterErasedValue) {
        out.slot = field.value.kind == ValueKind::Enum
                       ? EnumBoxSlotAccess(UnderlyingOf(enumeration))
                       : nullptr;
        return out.slot != nullptr;
    }

    if (box.enter == &PathEnterErasedStruct) {
        out.ops.value = box.slot->value;
        return true;
    }

    if (box.enter == &PathEnterErasedMap) {
        out.ops.value = box.slot->value;
        out.erasedCopy = &CopyErasedMapBox;
        return true;
    }

    if (box.enter != &PathEnterErasedArray) {
        return false;
    }

    out.ops.value = box.slot->value;
    out.ops.element = &ErasedArrayElementAddress;
    out.ops.resize = &ErasedArrayResize;
    out.erasedCopy = &CopyErasedArrayBox;
    if (field.element.kind != ValueKind::Enum) {
        out.ops.elementValue = box.inner;
        return true;
    }

    out.elementSlot = EnumElementSlotAccess(UnderlyingOf(enumeration));
    return out.elementSlot != nullptr;
}

bool DescribeRuntimeMember(const ErasedStructLayout& layout, usize member, const FieldSchema& field,
                           const EnumSchema* enumeration, RuntimeValueAccess& out,
                           ValueSlotPart& part) noexcept {
    const ErasedStructMember& stored = layout.Member(member);
    if (stored.box != nullptr) {
        part = ValueSlotPart::Structure;
        return DescribeBoxValue(*stored.box, field, enumeration, out);
    }

    out = RuntimeValueAccess{};
    if (stored.inner != nullptr) {
        part = ValueSlotPart::Structure;
        out.ops.value = stored.inner;
        return true;
    }

    const ValueKind kind = stored.type.kind;
    if (kind == ValueKind::Utf8String) {
        part = ValueSlotPart::Text;
        out.ops.value = &ValueOpsOf<String>();
        return true;
    }

    part = ValueSlotPart::Slot;
    out.slot = MemberValueSlotAccess(kind, UnderlyingOf(enumeration));
    return out.slot != nullptr;
}

} // namespace rocks::detail
