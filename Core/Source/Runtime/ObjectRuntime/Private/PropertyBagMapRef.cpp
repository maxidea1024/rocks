#include <Object/PropertyBagMapRef.h>

#include <Object/ExternalFieldOps.h>

#include "PropertyBagValueRules.h"

// 매개변수 묶음 Map 멤버 접근이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절). 상자는 형식
// 지움 Map(detail::ErasedMap — 키·값 칸 정규형, struct 값은 칸 structure)이다.
namespace rocks {

namespace {

detail::ErasedMap& BagErasedMap(void* box) noexcept {
    return *static_cast<detail::ErasedMap*>(box);
}

// key를 검사해 상자 allocator의 키 칸으로 만든다(쓰기와 같은 검사 — 종류·범위·enum·Class).
Result<void> BagMapKey(const PropertyBagLayout& layout, usize member, const ValueType& type,
                       const FieldValue& key, detail::ErasedSlot& slot) noexcept {
    if (auto checked =
            detail::CheckPropertyBagValue(layout.Types(), layout.MemberKeyLease(member), type, key);
        !checked) {
        return checked;
    }

    return detail::AssignErasedSlot(type.kind, key, slot);
}

// 찾기 키 칸이다(종류·enum ID만 검사 — 범위 밖·미선언·파생 아님은 칸 비교에서 없음이 된다).
Result<void> BagMapLookupKey(const ValueType& type, const FieldValue& key,
                             detail::ErasedSlot& slot) noexcept {
    if (auto checked = detail::CheckPropertyBagLookup(type, key); !checked) {
        return checked;
    }

    return detail::AssignErasedSlot(type.kind, key, slot);
}

} // namespace

usize PropertyBagMapView::Num() const noexcept {
    return BagErasedMap(box_).Count();
}

Result<bool> PropertyBagMapView::Contains(const FieldValue& key) const noexcept {
    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot slot = map.MakeSlot();
    if (auto made = BagMapLookupKey(MapKeyType(), key, slot); !made) {
        return Result<bool>::Failure(made.Error());
    }

    return Result<bool>::Success(map.Map().Contains(slot));
}

Result<void> PropertyBagMapView::Find(const FieldValue& key, FieldValue& out) const noexcept {
    if (MapValueType().kind == ValueKind::Struct) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot slot = map.MakeSlot();
    if (auto made = BagMapLookupKey(MapKeyType(), key, slot); !made) {
        return made;
    }

    const detail::ErasedSlot* value = map.Map().Find(slot);
    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return detail::CopyErasedSlotValue(MapValueType(), *value, out);
}

Result<const void*> PropertyBagMapView::FindStruct(const FieldValue& key,
                                                   TypeId structType) const noexcept {
    const ValueType& valueType = MapValueType();
    if (valueType.kind != ValueKind::Struct || valueType.type != structType) {
        return Result<const void*>::Failure(ErrorCode::TypeMismatch);
    }

    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot slot = map.MakeSlot();
    if (auto made = BagMapLookupKey(MapKeyType(), key, slot); !made) {
        return Result<const void*>::Failure(made.Error());
    }

    const detail::ErasedSlot* value = map.Map().Find(slot);
    if (value == nullptr) {
        return Result<const void*>::Failure(ErrorCode::NotFound);
    }

    return Result<const void*>::Success(value->structure);
}

Result<void> PropertyBagMapView::GetKeys(Array<FieldValue>& out) const noexcept {
    detail::ErasedMap& map = BagErasedMap(box_);
    const usize start = out.Size();
    if (auto reserved = out.TryReserve(start + map.Count()); !reserved) {
        return reserved;
    }

    Allocator& allocator = out.GetAllocator();
    const ValueType& keyType = MapKeyType();
    Result<void> result = Result<void>::Success();
    map.Map().ForEach([&](const detail::ErasedSlot& key, const detail::ErasedSlot&) noexcept {
        if (!result) {
            return;
        }

        FieldValue value(allocator);
        result = detail::CopyErasedSlotValue(keyType, key, value);
        if (result) {
            static_cast<void>(out.TryPushBack(Move(value))); // 예약했다
        }
    });
    if (!result) {
        // 실패면 out을 부르기 전 크기로 되돌린다(지우기는 할당하지 않는다).
        static_cast<void>(out.TryRemoveAt(start, out.Size() - start));
    }

    return result;
}

Result<void> PropertyBagMapRef::Place(detail::ErasedSlot&& key,
                                      detail::ErasedSlot&& value) noexcept {
    detail::ErasedMap& map = BagErasedMap(box_);
    if (!map.Map().Contains(key) && map.Count() >= MaxArrayElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto placed = map.Map().InsertOrAssign(Move(key), Move(value));
    return placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
}

Result<void> PropertyBagMapRef::Add(const FieldValue& key) noexcept {
    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot slot = map.MakeSlot();
    if (auto made = BagMapKey(*layout_, member_, MapKeyType(), key, slot); !made) {
        return made;
    }

    if (map.Map().Contains(slot)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 기본 값: struct는 기본 생성 값, enum은 대체 규칙 값, 그 밖은 0·빈 칸이다.
    detail::ErasedSlot value = map.MakeSlot();
    const ValueType& valueType = MapValueType();
    if (valueType.kind == ValueKind::Struct) {
        if (auto made = detail::MakeErasedStructSlot(*layout_->StructOps(member_),
                                                     map.GetAllocator(), value);
            !made) {
            return made;
        }
    } else if (valueType.kind == ValueKind::Enum) {
        value.bits =
            static_cast<uint64>(detail::PropertyBagEnumDefault(layout_->MemberTypeLease(member_)));
    }

    return Place(Move(slot), Move(value));
}

Result<void> PropertyBagMapRef::Set(const FieldValue& key, const FieldValue& value) noexcept {
    const ValueType& valueType = MapValueType();
    if (valueType.kind == ValueKind::Struct) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot keySlot = map.MakeSlot();
    if (auto made = BagMapKey(*layout_, member_, MapKeyType(), key, keySlot); !made) {
        return made;
    }

    if (auto checked = detail::CheckPropertyBagValue(
            layout_->Types(), layout_->MemberTypeLease(member_), valueType, value);
        !checked) {
        return checked;
    }

    detail::ErasedSlot valueSlot = map.MakeSlot();
    if (auto assigned = detail::AssignErasedSlot(valueType.kind, value, valueSlot); !assigned) {
        return assigned;
    }

    return Place(Move(keySlot), Move(valueSlot));
}

Result<void> PropertyBagMapRef::SetStruct(const FieldValue& key, TypeId structType,
                                          const void* value) noexcept {
    const ValueType& valueType = MapValueType();
    if (valueType.kind != ValueKind::Struct || valueType.type != structType) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot keySlot = map.MakeSlot();
    if (auto made = BagMapKey(*layout_, member_, MapKeyType(), key, keySlot); !made) {
        return made;
    }

    const RuntimeValueOps& inner = *layout_->StructOps(member_);
    detail::ErasedSlot valueSlot = map.MakeSlot();
    if (auto made = detail::MakeErasedStructSlot(inner, map.GetAllocator(), valueSlot); !made) {
        return made;
    }

    if (auto copied = inner.copy(valueSlot.structure, value, map.GetAllocator()); !copied) {
        return copied;
    }

    return Place(Move(keySlot), Move(valueSlot));
}

Result<void*> PropertyBagMapRef::FindMutableStruct(const FieldValue& key,
                                                   TypeId structType) noexcept {
    auto found = FindStruct(key, structType);
    if (!found) {
        return Result<void*>::Failure(found.Error());
    }

    return Result<void*>::Success(const_cast<void*>(found.Value()));
}

Result<void> PropertyBagMapRef::Remove(const FieldValue& key) noexcept {
    detail::ErasedMap& map = BagErasedMap(box_);
    detail::ErasedSlot slot = map.MakeSlot();
    if (auto made = BagMapLookupKey(MapKeyType(), key, slot); !made) {
        return made;
    }

    return map.Map().Erase(slot) ? Result<void>::Success()
                                 : Result<void>::Failure(ErrorCode::NotFound);
}

void PropertyBagMapRef::Empty() noexcept {
    BagErasedMap(box_).Clear();
}

} // namespace rocks
