#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <TextCatalog/TextService.h>

// 서식 언어(숫자·날짜 표기) 값 다루기다(Docs/Design/Localization 8.8절 LZ10c — TextService와 처음
// 언어 고르기가 같이 쓴다).
namespace rocks::textcatalog {

// 서식 언어로 쓸 수 있는 태그로 읽는다. 오류: 태그 문법·pseudo 태그 InvalidArgument, CLDR 표에 없는
// 언어 Unsupported, 너무 긴 태그 CapacityExceeded.
Result<CultureTag> ParseFormatCulture(StringView culture) noexcept;

// OS 지역 서식 언어 culture(빈 뷰면 없음)를 쓸지 정한다. 쓰면 그 뷰, 쓰지 않으면 로그 뒤 빈 뷰다.
// use가 Translated면 그 언어의 번역이 있거나 원문 언어일 때만 쓴다. 오류:
// TextService::HasTranslation의 오류.
Result<StringView> ChooseOsFormatCulture(const TextService& service, StringView culture,
                                         OsFormatCultureUse use) noexcept;

} // namespace rocks::textcatalog
