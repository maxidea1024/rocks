#pragma once

#include <Base/TypeTraits.h>

// 리플렉션 PropertyBag 필드(ValueKind::PropertyBag — 리플렉션 B9n,
// Docs/Design/ReflectionExtensions.ko.md 28절)의 C++ 형식 판정이다. 생성 접근·codec·경로 템플릿이
// 멤버 형식을 가른다. PropertyBag.h는 배치(PropertyBagLayout.h)를 거쳐 생성 codec 사슬을
// include하므로, 사슬 쪽은 완전한 형식 없이 이 판정만 쓴다(전방 선언).
//
// 사용 예:
//   if constexpr (detail::PropertyBagField<Member>::Supported) { /* PropertyBag 멤버 */ }
namespace rocks {

class PropertyBag;

namespace detail {

template <class T>
struct PropertyBagField {
    static constexpr bool Supported = IsSameV<T, PropertyBag>;
};

} // namespace detail

} // namespace rocks
