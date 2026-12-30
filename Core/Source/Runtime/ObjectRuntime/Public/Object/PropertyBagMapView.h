#pragma once

#include <Core/Containers/Array.h>
#include <Object/PropertyBagLayout.h>
#include <Object/RuntimeTypeOps.h>

// 매개변수 묶음 Map 멤버의 읽기 view다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.13절 — UE
// const FPropertyBagMapRef 대응). PropertyBag::GetMap이 만든다. 유효 기간(서술 변경·대입·
// Reset·이동·소멸 전까지)과 스레드는 ArrayView와 같다. 상자는 형식 지움 Map(XF9 — Name 키·값은 서술
// 검사가 거부한다)이다. 순번 접근은 없다 — 순회는 GetKeys 사본으로 한다.
//
// 사용 예:
//   auto costs = bag.GetMap("Costs");
//   if (!costs) { return Result<void>::Failure(costs.Error()); }
//   FieldValue cost(allocator);
//   if (auto found = costs.Value().Find(key, cost); !found) { ... }   // 없으면 NotFound
namespace rocks {

class PropertyBag;

class ROCKS_OBJECTRUNTIME_API PropertyBagMapView {
public:
    // 항목 수다.
    usize Num() const noexcept;

    // 키·값 형식이다(enum·struct는 type이 그 ID, 참조는 대상 형식).
    const ValueType& MapKeyType() const noexcept {
        return layout_->MemberField(member_).key;
    }

    const ValueType& MapValueType() const noexcept {
        return layout_->MemberField(member_).element;
    }

    // key(키 종류)가 있는지다. 종류·enum ID가 다르면 TypeMismatch다. 범위 밖 정수·선언되지
    // 않은 enum·파생이 아닌 Class 키는 들어 있을 수 없으므로 거짓이다(Find·FindStruct·Remove는
    // NotFound — 찾기 검사는 모두 같다).
    Result<bool> Contains(const FieldValue& key) const noexcept;

    // key의 값을 out(값 종류 칸 — out의 allocator로 문자열 복사)에 담는다. 없으면 NotFound, struct
    // 값은 Unsupported(FindStruct를 쓴다)다.
    Result<void> Find(const FieldValue& key, FieldValue& out) const noexcept;

    // key의 struct 값 주소다(structType이 값 struct ID가 아니면 TypeMismatch, 없으면 NotFound).
    // 주소는 이 Map이 바뀔 때까지 유효하다.
    Result<const void*> FindStruct(const FieldValue& key, TypeId structType) const noexcept;

    // 키를 넣은 순서로 out 끝에 더한다(문자열은 out의 allocator로 복사 — OutOfMemory). 실패하면
    // out은 부르기 전 크기로 돌아간다.
    Result<void> GetKeys(Array<FieldValue>& out) const noexcept;

protected:
    friend class PropertyBag;

    PropertyBagMapView(const PropertyBagLayout& layout, usize member, void* box) noexcept
        : layout_(&layout), member_(member), box_(box) {
    }

    const PropertyBagLayout* layout_;
    usize member_;
    // 상자 값(detail::ErasedMap)이다. View는 읽기만 한다.
    void* box_;
};

} // namespace rocks
