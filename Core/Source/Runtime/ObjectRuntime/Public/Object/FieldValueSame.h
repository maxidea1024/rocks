#pragma once

#include <Object/RuntimeTypeOps.h>

namespace rocks {

// 두 단일 값(FieldValue)이 같은 값인지다: 종류·present가 같고 값이 같다(실수는 bit 단위 — NaN
// payload·-0도 구별한다, Enum은 enum 타입까지, Text는 저장 형태 byte — 저장할 수 없는 이력은 같지
// 않다, 참조는 handle). 대입 묶음의 같은 값 판정과 편집의 값 비교(EditField — Docs/Design/
// ChangeNotification.ko.md CN-D19)가 함께 쓴다. 할당하지 않는다.
//
// 사용 예:
//   if (SameFieldValue(current, next)) { return; }
ROCKS_OBJECTRUNTIME_API bool SameFieldValue(const FieldValue& left,
                                            const FieldValue& right) noexcept;

} // namespace rocks
