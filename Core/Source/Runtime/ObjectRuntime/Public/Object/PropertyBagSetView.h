#pragma once

#include <Core/Containers/Array.h>
#include <Object/PropertyBagLayout.h>
#include <Object/RuntimeTypeOps.h>

// 매개변수 묶음 Set 멤버의 읽기 view다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// const FPropertyBagSetRef 대응). PropertyBag::GetSet이 만든다. 유효 기간(서술 변경·대입·
// Reset·이동·소멸 전까지)과 스레드는 ArrayView와 같다. 순번 접근은 없다 — 순회는 GetValues 사본으로
// 한다 (Core 순서 Set은 지운 칸을 남겨 순번이 안정되지 않는다).
//
// 사용 예:
//   auto tags = bag.GetSet("Tags");
//   if (!tags) { return Result<void>::Failure(tags.Error()); }
//   auto present = tags.Value().Contains(value);   // value: 원소 종류의 FieldValue
namespace rocks {

class PropertyBag;

class ROCKS_OBJECTRUNTIME_API PropertyBagSetView {
public:
    // 원소 수다.
    usize Num() const noexcept;

    // 원소 형식이다(enum은 type이 그 ID, Soft·Class는 대상 형식).
    const ValueType& ElementType() const noexcept {
        return layout_->MemberField(member_).element;
    }

    // value(원소 종류)가 있는지다. 종류·enum ID가 다르면 TypeMismatch다. 범위 밖 정수·선언되지
    // 않은 enum·파생이 아닌 Class는 들어 있을 수 없으므로 거짓이다(Remove는 NotFound).
    Result<bool> Contains(const FieldValue& value) const noexcept;

    // 원소를 넣은 순서로 out 끝에 더한다(문자열은 out의 allocator로 복사 — OutOfMemory). 실패하면
    // out은 부르기 전 크기로 돌아간다.
    Result<void> GetValues(Array<FieldValue>& out) const noexcept;

protected:
    friend class PropertyBag;

    PropertyBagSetView(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : layout_(&layout), member_(member), box_(box) {
    }

    // 원소가 생성 Set 상자(Name 원소 — OrderedSet<Name>)인지다(아니면 형식 지움 Set — XF9).
    bool IsNameSet() const noexcept {
        return ElementType().kind == ValueKind::Name;
    }

    const PropertyBagLayout* layout_;
    usize member_;
    // 상자 값(OrderedSet<Name> 또는 detail::ErasedMap)이다. View는 읽기만 한다.
    void* box_;
};

} // namespace rocks
