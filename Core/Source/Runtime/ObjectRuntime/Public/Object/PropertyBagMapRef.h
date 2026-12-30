#pragma once

#include <Object/PropertyBagMapView.h>

// 매개변수 묶음 Map 멤버의 쓰기 참조다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// FPropertyBagMapRef 대응). PropertyBag::GetMutableMap이 만든다. 유효 기간·스레드는 View와 같다.
// 키·값 검사는 단일 값 쓰기와 같다. 실패한 쓰기는 Map을 바꾸지 않는다.
//
// 사용 예:
//   auto costs = bag.GetMutableMap("Costs");
//   if (!costs) { return Result<void>::Failure(costs.Error()); }
//   if (auto set = costs.Value().Set(key, cost); !set) { ... }   // 있으면 값을 바꾼다
namespace rocks {

class ROCKS_OBJECTRUNTIME_API PropertyBagMapRef : public PropertyBagMapView {
public:
    // key를 기본 값(단일 값 기본과 같다 — enum은 0이 선언됐으면 0, 아니면 첫 열거자)으로 더한다
    // (UE Add(Key) — 있으면 AlreadyExists, 항목 수가 MaxArrayElements면 CapacityExceeded).
    Result<void> Add(const FieldValue& key) noexcept;

    // key의 값을 value로 둔다(없으면 끝에 더하고, 있으면 자리를 지킨 채 바꾼다 — UE
    // Add(Key, Value)). struct 값은 Unsupported(SetStruct를 쓴다)다.
    Result<void> Set(const FieldValue& key, const FieldValue& value) noexcept;

    // key의 struct 값을 value(그 struct 값)의 깊은 사본으로 둔다(Set과 같은 자리 규칙).
    Result<void> SetStruct(const FieldValue& key, TypeId structType, const void* value) noexcept;

    // key의 struct 값 주소다(FindStruct와 같은 오류).
    Result<void*> FindMutableStruct(const FieldValue& key, TypeId structType) noexcept;

    // key를 지운다(없으면 NotFound — 찾기 검사는 Contains와 같다).
    Result<void> Remove(const FieldValue& key) noexcept;

    // 항목을 모두 지운다.
    void Empty() noexcept;

private:
    friend class PropertyBag;

    PropertyBagMapRef(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : PropertyBagMapView(layout, member, box) {
    }

    // 값 칸을 key 자리에 둔다(없으면 더하고 있으면 바꾼다).
    Result<void> Place(detail::ErasedSlot&& key, detail::ErasedSlot&& value) noexcept;
};

} // namespace rocks
