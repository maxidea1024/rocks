#include <Object/PropertyBagArrayRef.h>

#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/ClassRef.h>
#include <Object/ExternalFieldOps.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Fatal.h>

#include "PropertyBagValueRules.h"

// 매개변수 묶음 Array 멤버 접근이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절). 원소가
// 생성 Array<T> 상자면 원소 종류마다 C++ 형식으로(CopyTargetValue·WriteTargetValue), enum·struct
// 원소면 형식 지움 배열(detail::ErasedArray)로 다룬다.
namespace rocks {

namespace {

// 원소 종류의 컴파일 시간 표지다(CopyTargetValue·WriteTargetValue의 Target).
template <ValueKind Kind>
struct BagArrayKind {
    static constexpr ValueKind value = Kind;
};

// 생성 Array<T> 상자를 원소 종류의 C++ 형식으로 연다(visit(array, BagArrayKind<K>)).
template <class Visit>
decltype(auto) BagVisitArray(ValueKind element, void* box, Visit&& visit) noexcept {
    switch (element) {
    case ValueKind::Bool:
        return visit(*static_cast<Array<bool>*>(box), BagArrayKind<ValueKind::Bool>{});
    case ValueKind::Int8:
        return visit(*static_cast<Array<int8>*>(box), BagArrayKind<ValueKind::Int8>{});
    case ValueKind::Int16:
        return visit(*static_cast<Array<int16>*>(box), BagArrayKind<ValueKind::Int16>{});
    case ValueKind::Int32:
        return visit(*static_cast<Array<int32>*>(box), BagArrayKind<ValueKind::Int32>{});
    case ValueKind::Int64:
        return visit(*static_cast<Array<int64>*>(box), BagArrayKind<ValueKind::Int64>{});
    case ValueKind::UInt8:
        return visit(*static_cast<Array<uint8>*>(box), BagArrayKind<ValueKind::UInt8>{});
    case ValueKind::UInt16:
        return visit(*static_cast<Array<uint16>*>(box), BagArrayKind<ValueKind::UInt16>{});
    case ValueKind::UInt32:
        return visit(*static_cast<Array<uint32>*>(box), BagArrayKind<ValueKind::UInt32>{});
    case ValueKind::UInt64:
        return visit(*static_cast<Array<uint64>*>(box), BagArrayKind<ValueKind::UInt64>{});
    case ValueKind::Float32:
        return visit(*static_cast<Array<float>*>(box), BagArrayKind<ValueKind::Float32>{});
    case ValueKind::Float64:
        return visit(*static_cast<Array<double>*>(box), BagArrayKind<ValueKind::Float64>{});
    case ValueKind::Utf8String:
        return visit(*static_cast<Array<String>*>(box), BagArrayKind<ValueKind::Utf8String>{});
    case ValueKind::Name:
        return visit(*static_cast<Array<Name>*>(box), BagArrayKind<ValueKind::Name>{});
    case ValueKind::Text:
        return visit(*static_cast<Array<Text>*>(box), BagArrayKind<ValueKind::Text>{});
    case ValueKind::SoftObjectReference:
        return visit(*static_cast<Array<SoftObjectRef<Object>>*>(box),
                     BagArrayKind<ValueKind::SoftObjectReference>{});
    case ValueKind::WeakObjectReference:
        return visit(*static_cast<Array<WeakObjectRef<Object>>*>(box),
                     BagArrayKind<ValueKind::WeakObjectReference>{});
    case ValueKind::ClassReference:
        return visit(*static_cast<Array<ClassRef<Object>>*>(box),
                     BagArrayKind<ValueKind::ClassReference>{});
    default:
        platform::Fatal("PropertyBag array element kind has no generated box");
    }
}

// 기본 원소다(allocator를 받는 값 — String·Soft — 는 Array의 allocator로 만든다).
template <class T>
T BagNewElement(Allocator& allocator) noexcept {
    if constexpr (requires { T(allocator); }) {
        return T(allocator);
    } else {
        return T{};
    }
}

detail::ErasedArray& BagErased(void* box) noexcept {
    return *static_cast<detail::ErasedArray*>(box);
}

} // namespace

bool PropertyBagArrayView::IsErased() const noexcept {
    const ValueKind kind = ElementType().kind;
    return kind == ValueKind::Enum || kind == ValueKind::Struct;
}

usize PropertyBagArrayView::Num() const noexcept {
    if (IsErased()) {
        return BagErased(box_).Size();
    }

    return BagVisitArray(ElementType().kind, box_,
                         [](auto& array, auto) noexcept -> usize { return array.Size(); });
}

Result<void> PropertyBagArrayView::GetValue(usize index, FieldValue& out) const noexcept {
    if (index >= Num()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ValueType& element = ElementType();
    if (element.kind == ValueKind::Struct) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (element.kind == ValueKind::Enum) {
        out.kind = ValueKind::Enum;
        out.type = element.type;
        out.present = true;
        out.signedInteger = BagErased(box_).EnumAt(index);
        return Result<void>::Success();
    }

    return BagVisitArray(element.kind, box_, [&](auto& array, auto kind) noexcept {
        return detail::CopyTargetValue<decltype(kind)::value>(array[index], out);
    });
}

Result<const void*> PropertyBagArrayView::GetStruct(usize index, TypeId structType) const noexcept {
    const ValueType& element = ElementType();
    if (element.kind != ValueKind::Struct || element.type != structType) {
        return Result<const void*>::Failure(ErrorCode::TypeMismatch);
    }

    if (index >= Num()) {
        return Result<const void*>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<const void*>::Success(BagErased(box_).StructAt(index));
}

Result<void> PropertyBagArrayRef::SetValue(usize index, const FieldValue& value) noexcept {
    if (index >= Num()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ValueType& element = ElementType();
    if (element.kind == ValueKind::Struct) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto checked = detail::CheckPropertyBagValue(
            layout_->Types(), layout_->MemberTypeLease(member_), element, value);
        !checked) {
        return checked;
    }

    if (element.kind == ValueKind::Enum) {
        BagErased(box_).SetEnumAt(index, value.signedInteger);
        return Result<void>::Success();
    }

    return BagVisitArray(element.kind, box_, [&](auto& array, auto kind) noexcept {
        return detail::WriteTargetValue<decltype(kind)::value>(array[index], value);
    });
}

Result<void*> PropertyBagArrayRef::GetMutableStruct(usize index, TypeId structType) noexcept {
    auto found = GetStruct(index, structType);
    if (!found) {
        return Result<void*>::Failure(found.Error());
    }

    return Result<void*>::Success(const_cast<void*>(found.Value()));
}

Result<void> PropertyBagArrayRef::SetStruct(usize index, TypeId structType,
                                            const void* value) noexcept {
    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = GetMutableStruct(index, structType);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    return layout_->StructOps(member_)->copy(target.Value(), value, BagErased(box_).GetAllocator());
}

Result<usize> PropertyBagArrayRef::AddDefault() noexcept {
    const usize count = Num();
    if (count >= MaxArrayElements) {
        return Result<usize>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!IsErased()) {
        auto added = BagVisitArray(ElementType().kind, box_, [](auto& array, auto) noexcept {
            using Element = typename RemoveCvRefT<decltype(array)>::value_type;
            return array.TryPushBack(BagNewElement<Element>(array.GetAllocator()));
        });
        if (!added) {
            return Result<usize>::Failure(added.Error());
        }

        return Result<usize>::Success(count);
    }

    detail::ErasedArray& array = BagErased(box_);
    if (auto appended = array.AppendDefault(); !appended) {
        return Result<usize>::Failure(appended.Error());
    }

    if (ElementType().kind == ValueKind::Enum) {
        array.SetEnumAt(count, detail::PropertyBagEnumDefault(layout_->MemberTypeLease(member_)));
    }

    return Result<usize>::Success(count);
}

Result<usize> PropertyBagArrayRef::AddValue(const FieldValue& value) noexcept {
    // 쓰기 검사를 먼저 해 실패한 더하기가 원소를 남기지 않게 한다.
    const ValueType& element = ElementType();
    if (element.kind == ValueKind::Struct) {
        return Result<usize>::Failure(ErrorCode::Unsupported);
    }

    if (auto checked = detail::CheckPropertyBagValue(
            layout_->Types(), layout_->MemberTypeLease(member_), element, value);
        !checked) {
        return Result<usize>::Failure(checked.Error());
    }

    auto added = AddDefault();
    if (!added) {
        return added;
    }

    if (auto written = SetValue(added.Value(), value); !written) {
        static_cast<void>(RemoveAt(added.Value()));
        return Result<usize>::Failure(written.Error());
    }

    return added;
}

Result<usize> PropertyBagArrayRef::AddStruct(TypeId structType, const void* value) noexcept {
    const ValueType& element = ElementType();
    if (element.kind != ValueKind::Struct || element.type != structType) {
        return Result<usize>::Failure(ErrorCode::TypeMismatch);
    }

    if (value == nullptr) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = AddDefault();
    if (!added) {
        return added;
    }

    if (auto written = SetStruct(added.Value(), structType, value); !written) {
        static_cast<void>(RemoveAt(added.Value()));
        return Result<usize>::Failure(written.Error());
    }

    return added;
}

Result<void> PropertyBagArrayRef::InsertDefault(usize index) noexcept {
    const usize count = Num();
    if (index > count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (count >= MaxArrayElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!IsErased()) {
        return BagVisitArray(ElementType().kind, box_, [&](auto& array, auto) noexcept {
            using Element = typename RemoveCvRefT<decltype(array)>::value_type;
            return array.TryInsert(BagNewElement<Element>(array.GetAllocator()), index);
        });
    }

    detail::ErasedArray& array = BagErased(box_);
    if (auto reserved = array.Reserve(count + 1); !reserved) {
        return reserved;
    }

    if (auto inserted = array.InsertDefaultWithinCapacity(index); !inserted) {
        return inserted;
    }

    if (ElementType().kind == ValueKind::Enum) {
        array.SetEnumAt(index, detail::PropertyBagEnumDefault(layout_->MemberTypeLease(member_)));
    }

    return Result<void>::Success();
}

Result<void> PropertyBagArrayRef::RemoveAt(usize index) noexcept {
    if (index >= Num()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsErased()) {
        BagErased(box_).RemoveAt(index);
        return Result<void>::Success();
    }

    return BagVisitArray(ElementType().kind, box_,
                         [&](auto& array, auto) noexcept { return array.TryRemoveAt(index); });
}

void PropertyBagArrayRef::Empty() noexcept {
    if (IsErased()) {
        BagErased(box_).Release();
        return;
    }

    BagVisitArray(ElementType().kind, box_, [](auto& array, auto) noexcept { array.Clear(); });
}

} // namespace rocks
