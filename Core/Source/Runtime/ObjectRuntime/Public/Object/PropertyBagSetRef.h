#pragma once

#include <Object/PropertyBagSetView.h>

// 매개변수 묶음 Set 멤버의 쓰기 참조다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// FPropertyBagSetRef 대응). PropertyBag::GetMutableSet이 만든다. 유효 기간·스레드는 View와 같다.
// 원소 검사는 단일 값 쓰기와 같다. 실패한 더하기·지우기는 Set을 바꾸지 않는다.
//
// 사용 예:
//   auto tags = bag.GetMutableSet("Tags");
//   if (!tags) { return Result<void>::Failure(tags.Error()); }
//   if (auto added = tags.Value().Add(value); !added) { ... }   // 있으면 AlreadyExists
namespace rocks {

class ROCKS_OBJECTRUNTIME_API PropertyBagSetRef : public PropertyBagSetView {
public:
    // value를 끝에 더한다(UE FPropertyBagSetRef::AddValue — 있으면 AlreadyExists, 원소 수가
    // MaxArrayElements면 CapacityExceeded).
    Result<void> Add(const FieldValue& value) noexcept;

    // value를 지운다(없으면 NotFound — 찾기 검사는 Contains와 같다).
    Result<void> Remove(const FieldValue& value) noexcept;

    // 원소를 모두 지운다.
    void Empty() noexcept;

private:
    friend class PropertyBag;

    PropertyBagSetRef(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : PropertyBagSetView(layout, member, box) {
    }
};

} // namespace rocks
