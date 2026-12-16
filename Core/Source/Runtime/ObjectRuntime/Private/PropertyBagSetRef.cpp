#include <Object/PropertyBagSetRef.h>

#include <Core/Containers/OrderedSet.h>
#include <Core/Text/Name.h>
#include <Object/ExternalFieldOps.h>

#include "PropertyBagValueRules.h"

// 매개변수 묶음 Set 멤버 접근이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절). Name 원소는
// 생성 OrderedSet<Name> 상자, 그 밖은 형식 지움 Set(detail::ErasedMap — 칸 정규형)이다.
namespace rocks {

namespace {

OrderedSet<Name>& BagNameSet(void* box) noexcept {
    return *static_cast<OrderedSet<Name>*>(box);
}

detail::ErasedMap& BagErasedSet(void* box) noexcept {
    return *static_cast<detail::ErasedMap*>(box);
}

} // namespace

usize PropertyBagSetView::Num() const noexcept {
    return IsNameSet() ? BagNameSet(box_).Count() : BagErasedSet(box_).Count();
}

Result<bool> PropertyBagSetView::Contains(const FieldValue& value) const noexcept {
    if (auto checked = detail::CheckPropertyBagLookup(ElementType(), value); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (IsNameSet()) {
        return Result<bool>::Success(BagNameSet(box_).Contains(value.name));
    }

    detail::ErasedMap& set = BagErasedSet(box_);
    detail::ErasedSlot key = set.MakeSlot();
    if (auto assigned = detail::AssignErasedSlot(ElementType().kind, value, key); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(set.Set().Contains(key));
}

Result<void> PropertyBagSetView::GetValues(Array<FieldValue>& out) const noexcept {
    const usize start = out.Size();
    if (auto reserved = out.TryReserve(start + Num()); !reserved) {
        return reserved;
    }

    Allocator& allocator = out.GetAllocator();
    if (IsNameSet()) {
        for (const Name& name : BagNameSet(box_)) {
            FieldValue value(allocator);
            value.kind = ValueKind::Name;
            value.name = name;
            static_cast<void>(out.TryPushBack(Move(value))); // 예약했다
        }

        return Result<void>::Success();
    }

    Result<void> result = Result<void>::Success();
    const ValueType& element = ElementType();
    BagErasedSet(box_).Set().ForEach([&](const detail::ErasedSlot& slot) noexcept {
        if (!result) {
            return;
        }

        FieldValue value(allocator);
        result = detail::CopyErasedSlotValue(element, slot, value);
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

Result<void> PropertyBagSetRef::Add(const FieldValue& value) noexcept {
    if (auto checked = detail::CheckPropertyBagValue(
            layout_->Types(), layout_->MemberTypeLease(member_), ElementType(), value);
        !checked) {
        return checked;
    }

    if (Num() >= MaxArrayElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Result<InsertOutcome> added = Result<InsertOutcome>::Success(InsertOutcome::Inserted);
    if (IsNameSet()) {
        added = BagNameSet(box_).Add(Name(value.name));
    } else {
        detail::ErasedMap& set = BagErasedSet(box_);
        detail::ErasedSlot key = set.MakeSlot();
        if (auto assigned = detail::AssignErasedSlot(ElementType().kind, value, key); !assigned) {
            return assigned;
        }

        added = set.Set().Add(Move(key));
    }

    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return added.Value() == InsertOutcome::AlreadyPresent
               ? Result<void>::Failure(ErrorCode::AlreadyExists)
               : Result<void>::Success();
}

Result<void> PropertyBagSetRef::Remove(const FieldValue& value) noexcept {
    if (auto checked = detail::CheckPropertyBagLookup(ElementType(), value); !checked) {
        return checked;
    }

    bool erased = false;
    if (IsNameSet()) {
        erased = BagNameSet(box_).Erase(value.name);
    } else {
        detail::ErasedMap& set = BagErasedSet(box_);
        detail::ErasedSlot key = set.MakeSlot();
        if (auto assigned = detail::AssignErasedSlot(ElementType().kind, value, key); !assigned) {
            return assigned;
        }

        erased = set.Set().Erase(key);
    }

    return erased ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

void PropertyBagSetRef::Empty() noexcept {
    if (IsNameSet()) {
        BagNameSet(box_).Clear();
    } else {
        BagErasedSet(box_).Clear();
    }
}

} // namespace rocks
