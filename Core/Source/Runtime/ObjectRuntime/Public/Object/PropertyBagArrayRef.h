#pragma once

#include <Object/PropertyBagArrayView.h>

// 매개변수 묶음 Array 멤버의 쓰기 참조다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// FPropertyBagArrayRef 대응). PropertyBag::GetMutableArray가 만든다. 유효 기간·스레드는 View와
// 같다. 원소 쓰기 검사는 단일 값 쓰기와 같다(종류·enum ID는 TypeMismatch, 좁은 정수 범위 밖은
// Overflow, 선언되지 않은 enum 값은 InvalidArgument, Class Base의 파생이 아니면 TypeMismatch).
// 실패한 쓰기·더하기는 Array를 바꾸지 않는다.
//
// 사용 예:
//   auto speeds = bag.GetMutableArray("Speeds");
//   if (!speeds) { return Result<void>::Failure(speeds.Error()); }
//   FieldValue value(allocator);
//   value.kind = ValueKind::Float32;
//   value.float32 = 600.0f;
//   if (auto added = speeds.Value().AddValue(value); !added) { ... }
namespace rocks {

class ROCKS_OBJECTRUNTIME_API PropertyBagArrayRef : public PropertyBagArrayView {
public:
    // index 원소에 쓴다(범위 밖 InvalidArgument, struct 원소 Unsupported — SetStruct를 쓴다).
    Result<void> SetValue(usize index, const FieldValue& value) noexcept;

    // index struct 원소의 주소다(GetStruct와 같은 오류).
    Result<void*> GetMutableStruct(usize index, TypeId structType) noexcept;

    // index struct 원소에 value(그 struct 값)를 깊게 복사한다.
    Result<void> SetStruct(usize index, TypeId structType, const void* value) noexcept;

    // 끝에 원소를 더하고 그 순번을 돌려준다. 원소 수가 MaxArrayElements면 CapacityExceeded다.
    // AddDefault의 기본 원소는 단일 값 기본과 같다(enum은 0이 선언됐으면 0, 아니면 첫 열거자).
    Result<usize> AddValue(const FieldValue& value) noexcept;
    Result<usize> AddStruct(TypeId structType, const void* value) noexcept;
    Result<usize> AddDefault() noexcept;

    // index 자리에 기본 원소를 넣는다(index ≤ Num — 아니면 InvalidArgument, 뒤 원소는 민다).
    Result<void> InsertDefault(usize index) noexcept;

    // index 원소를 지운다(범위 밖 InvalidArgument — 뒤 원소는 당긴다).
    Result<void> RemoveAt(usize index) noexcept;

    // 원소를 모두 지운다.
    void Empty() noexcept;

private:
    friend class PropertyBag;

    PropertyBagArrayRef(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : PropertyBagArrayView(layout, member, box) {
    }
};

} // namespace rocks
