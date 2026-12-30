#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>

// 언어 표시 이름이다(Docs/Design/Localization 8.4절 "LZ5e5b 구현 규칙" — UE ICU
// Locale::getDisplayName). 이름은 CLDR 49 localenames의 생성 테이블(CldrNames.generated.h)에서
// 온다.
namespace rocks {

// culture의 이름을 displayCulture의 언어로 쓴다(UE FCulture::GetDisplayName — 표준 이름, 방언 이름
// "British English"는 쓰지 않는다). 언어 이름 뒤에 문자 체계·지역·변형 이름을 localeSeparator로
// 이어 localePattern으로 붙인다(ICU처럼 뒤 이름들 속 괄호는 대괄호로 바꾼다): en으로 en-GB는
// "English (United Kingdom)", zh-Hans는 "Chinese (Simplified)", en-MM은 "English (Myanmar
// [Burma])", ko로 en은 "영어". 변형은 하나씩 이름을 찾는다(ICU는 여러 변형을 한 키로 찾는다
// — 8.4절). 표시 로캘은 변형이 있으면 먼저 displayCulture의 비교형(el-polyton), 그다음 부모 사슬
// (BuildCultureChain)에서 테이블에 있는 첫 로캘이고, 없으면(테이블 밖 언어 — likely subtags에 없는
// 언어 포함) CLDR root다(ICU와 달리 기본 로캘을 거치지 않는다). 이름이 없는 subtag는 코드
// 그대로다(UTS #35 — root의 이름은 코드다). 반환 문자열은 문구 allocator(TextAllocator)이고
// 호출자가 가진다. 어느 스레드에서나 부를 수 있다(테이블은 읽기 전용).
//
// 오류: 빈 태그·pseudo 언어(8.5절 — CLDR 언어가 아니다) InvalidArgument, CultureMatchForm·
// BuildCultureChain의 그 밖의 오류(CapacityExceeded), 생성 테이블의 패턴이 깨짐 CorruptData,
// 문자열 붙이기의 String 오류(할당 실패 등).
//
// 사용 예:
//   auto name = CultureDisplayName(korean, english);   // "Korean"
//   if (name) { label = name.Value().View(); }
ROCKS_TEXTCATALOG_API Result<String> CultureDisplayName(const CultureTag& culture,
                                                        const CultureTag& displayCulture) noexcept;

// culture 자신의 언어로 쓴 이름이다(UE FCulture::GetNativeName — CultureDisplayName(culture,
// culture)): ko는 "한국어", ja는 "日本語", fr-CA는 "français (Canada)". 오류는 CultureDisplayName과
// 같다.
//
// 사용 예:
//   auto native = CultureNativeName(japanese);   // "日本語"
ROCKS_TEXTCATALOG_API Result<String> CultureNativeName(const CultureTag& culture) noexcept;

// 언어를 고르는 목록의 글자다(UE SCulturePicker — "{이름} [{자기 이름}]"). displayCulture로 쓴
// 이름과 자기 이름이 같으면 이름 하나다. displayCulture가 pseudo 언어면 원문 언어로 쓴다. 그 밖의
// 오류는 CultureDisplayName과 같다.
//
// 사용 예:
//   auto option = CultureOptionName(korean, english);   // "Korean [한국어]"
//   auto same = CultureOptionName(english, english);    // "English"
ROCKS_TEXTCATALOG_API Result<String> CultureOptionName(const CultureTag& culture,
                                                       const CultureTag& displayCulture) noexcept;

} // namespace rocks
