#pragma once

#include <Object/RuntimeTypeOps.h>

namespace rocks {

// 두 단일 값(FieldValue)이 같은 값인지다: 종류·present가 같고 값이 같다(실수는 bit 단위 — NaN
// payload·-0도 구별한다, Enum은 enum 타입까지, Name은 표시 글자의 대소문자까지, Text는 아래, 참조는
// handle). 대입 묶음의 같은 값 판정과 편집의 값 비교(EditField — ChangeNotification.ko.md
// CN-D19)가 함께 쓴다. 할당하지 않는다.
//
// Text의 잎(비어 있음·Invariant·Localized·코드 문구)은 저장 형태의 칸으로, 조합 문구(Format·
// 숫자·대소문자 이력)는 이력 구조(Text::IsIdentical)로 견준다. 저장할 수 없는 메타데이터 문구는
// 단독이면 자기 자신과도 같지 않다(조합 문구의 인자로 든 것은 구조로 견준다).
//
// 사용 예:
//   if (SameFieldValue(current, next)) { return; }
ROCKS_OBJECTRUNTIME_API bool SameFieldValue(const FieldValue& left,
                                            const FieldValue& right) noexcept;

} // namespace rocks
