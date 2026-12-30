#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 모듈 안에서 나눠 쓰는 태그 이름 비교다(Docs/Design/TagDictionary.ko.md 3절).
namespace rocks::tags::detail {

// byte 순 비교다(음수·0·양수). 사전의 이름 순과 TagId 번호가 이 순서다.
int CompareTagNames(StringView left, StringView right) noexcept;

// ASCII 대소문자를 무시한 byte 순 비교다(대소문자만 다른 이름 찾기).
int CompareTagNamesIgnoringCase(StringView left, StringView right) noexcept;

// 이름의 마지막 '.' 위치다. 없으면 name.ByteCount()다.
usize LastTagSeparator(StringView name) noexcept;

} // namespace rocks::tags::detail
