#pragma once

#include <Base/Types.h>

namespace rocks::material {

// 번역 규칙 버전이다(Docs/Design/MaterialSystem 6.8절 "머티리얼 설정 규칙"). 번역기의 오류 규칙을
// 더하거나 조이면 올린다. 같은 입력에서 다른 결과가 나오게 되어도 올린다. 문맥 값 표
// (MaterialContextValueTable.cpp)의 행을 바꾼 것도 그렇다. 번역 결과를 캐시하는
// 쪽(MaterialCook의 번역 키·쿠킹 설정 키)이 이 값을 키에 넣어, 전에 성공한 번역이 적중해 새 오류를
// 가리지 않게 한다.
inline constexpr uint32 MaterialTranslationRuleVersion = 14;

} // namespace rocks::material
