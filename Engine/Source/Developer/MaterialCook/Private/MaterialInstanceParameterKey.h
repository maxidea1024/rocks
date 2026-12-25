#pragma once

#include <MaterialCook/MaterialInstanceParameter.h>

namespace rocks::detail {

// override의 키가 parameter를 가리키는가다(Docs/Design/MaterialEditor 15.4절). static 값은 호출
// 위치와 소유 에셋을 가리지 않는다(MaterialStaticParameterValue::scope). 읽기와 쓰기가 같은 규칙을
// 쓴다.
bool IsOverrideOf(const material::ParameterKey& key,
                  const MaterialInstanceParameter& parameter) noexcept;

} // namespace rocks::detail
