#pragma once

#include <Base/TypeTraits.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialCook/MaterialInstanceParameter.h>

namespace rocks::detail {

// override의 키가 parameter를 가리키는가다(Docs/Design/MaterialEditor 15.4절). static 값은 호출
// 위치와 소유 에셋을 가리지 않는다(MaterialStaticParameterValue::scope). 읽기와 쓰기가 같은 규칙을
// 쓴다.
bool IsOverrideOf(const material::ParameterKey& key,
                  const MaterialInstanceParameter& parameter) noexcept;

// 함수 인스턴스의 override면 이것이다. 번역은 함수 안에서 노드와 호출 위치만으로 값을 찾으므로
// (Docs/Design/MaterialSystem 12.9절 MS6c) 소유 에셋을 보지 않는다. 함수를 복제해 부모를 바꾼
// 인스턴스의 값도 그대로 걸린다.
bool IsFunctionOverrideOf(const material::ParameterKey& key,
                          const MaterialInstanceParameter& parameter) noexcept;

using OverrideMatch = bool (*)(const material::ParameterKey&,
                               const MaterialInstanceParameter&) noexcept;

// Instance(MaterialInstance나 MaterialFunctionInstance)의 override를 견주는 함수다.
template <typename Instance>
constexpr OverrideMatch OverrideMatchOf() noexcept {
    return IsSameV<RemoveCvRefT<Instance>, MaterialFunctionInstance> ? &IsFunctionOverrideOf
                                                                     : &IsOverrideOf;
}

} // namespace rocks::detail
