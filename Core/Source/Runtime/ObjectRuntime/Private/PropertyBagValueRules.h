#pragma once

#include <Object/PropertyBagLayout.h>
#include <Object/RuntimeTypeOps.h>

// 매개변수 묶음 값 쓰기 규칙이다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.12·2.13절). 단일 값
// 멤버(PropertyBag)와 컨테이너 원소·키·값(PropertyBagArrayRef·SetRef·MapRef)이 같은 규칙을 쓴다.
namespace rocks::detail {

// value를 type 자리(단일 값 멤버·원소·Map 키·값)에 쓸 수 있는지다. 종류가 다르거나 unset이거나
// enum ID가 다르면 TypeMismatch, 좁은 정수 종류의 범위 밖은 Overflow, 선언되지 않은 enum 값은
// InvalidArgument, Class 값이 Base의 파생이 아니면 TypeMismatch(미등록 NotFound, 0은 null)다.
// typeLease는 그 자리 형식의 lease(enum·Class Base — 배치가 쥔 것, 그 밖은 빈 lease)다.
Result<void> CheckPropertyBagValue(TypeRegistry& types, const TypeLease& typeLease,
                                   const ValueType& type, const FieldValue& value) noexcept;

// value로 type 자리(Set 원소·Map 키)를 찾을 수 있는지다. 종류가 다르거나 unset이거나 enum ID가
// 다르면 TypeMismatch다. 범위 밖 정수·선언되지 않은 enum·파생이 아닌 Class는 들어 있을 수 없으므로
// 오류가 아니라 찾는 쪽에서 없음이 된다(UE Contains·Find·Remove와 같다).
Result<void> CheckPropertyBagLookup(const ValueType& type, const FieldValue& value) noexcept;

// type 자리의 기본 enum 값이다(EnumReplacementValue — 0이 선언됐으면 0, 아니면 첫 열거자).
int64 PropertyBagEnumDefault(const TypeLease& typeLease) noexcept;

} // namespace rocks::detail
