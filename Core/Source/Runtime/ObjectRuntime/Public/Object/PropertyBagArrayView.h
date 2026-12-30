#pragma once

#include <Object/PropertyBagLayout.h>
#include <Object/RuntimeTypeOps.h>

// 매개변수 묶음 Array 멤버의 읽기 view다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// const FPropertyBagArrayRef 대응). PropertyBag::GetArray가 만든다. 배치를 lease 없이 가리키므로
// 묶음의 서술 변경·대입·Reset·이동(원천 쪽)·소멸 전까지만 유효하고, 묶음과 같은 소유 스레드
// 에서만 쓴다.
//
// 사용 예:
//   auto speeds = bag.GetArray("Speeds");
//   if (!speeds) { return Result<void>::Failure(speeds.Error()); }
//   FieldValue value(allocator);
//   for (usize index = 0; index < speeds.Value().Num(); ++index) {
//       if (auto read = speeds.Value().GetValue(index, value); !read) { return read; }
//   }
namespace rocks {

class PropertyBag;

class ROCKS_OBJECTRUNTIME_API PropertyBagArrayView {
public:
    // 원소 수다.
    usize Num() const noexcept;

    // 원소 형식이다(enum·struct는 type이 그 ID, 참조는 대상 형식).
    const ValueType& ElementType() const noexcept {
        return layout_->MemberField(member_).element;
    }

    // index 원소를 out(그 종류 칸 — out의 allocator로 문자열 복사)에 담는다. 범위 밖은
    // InvalidArgument, struct 원소는 Unsupported(GetStruct를 쓴다)다.
    Result<void> GetValue(usize index, FieldValue& out) const noexcept;

    // index struct 원소의 주소다(structType이 원소 struct ID가 아니면 TypeMismatch, 범위 밖은
    // InvalidArgument). 주소는 이 Array가 바뀔 때까지 유효하다.
    Result<const void*> GetStruct(usize index, TypeId structType) const noexcept;

protected:
    friend class PropertyBag;

    PropertyBagArrayView(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : layout_(&layout), member_(member), box_(box) {
    }

    // 원소가 형식 지움 배열(enum·struct 원소 — XF8)인지다.
    bool IsErased() const noexcept;

    const PropertyBagLayout* layout_;
    usize member_;
    // 상자 값(생성 Array<T> 또는 detail::ErasedArray)이다. View는 읽기만 한다.
    void* box_;
};

} // namespace rocks
