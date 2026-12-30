#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 화면에 보일 글자의 대소문자를 언어 규칙대로 바꾼다(UE FText::ToUpper·ToLower가 쓰는 ICU
// u_strToUpper·u_strToLower와 같은 결과).
//
// 언제 쓰나: 제목을 대문자로 보이는 것처럼 사람이 읽을 글자를 바꿀 때. 화면 문구는 보통
// Localization의 Text::ToUpper나 CultureRules::TryToUpper가 언어에 맞는 규칙을 골라 부른다.
// 이름·식별자를 비교하는 데는 쓰지 않는다: 언어마다 결과가 다르다. 비교 키는
// TryMakeCaselessKey(Core/Text/Unicode.h), ASCII 이름은 String::ToUpperAscii다.
//
// 사용 예:
//   StringBuilder<128> title(allocator);
//   if (auto made = TryToUpper("Straße", CaseMappingLanguage::Root, title); !made) {
//       return made;
//   }
//   // title은 "STRASSE"다. Turkic이면 "diz"는 "DİZ", Greek이면 "Άλφα"는 "ΑΛΦΑ"다.
//
// 전체 대응이라 글자 수가 바뀔 수 있다(ß → SS). 정규화하지 않으므로 NFC 입력의 결과가 NFC가 아닐 수
// 있다. 데이터: Unicode 18.0.0. 설계: Docs/Design/CoreDataFoundations.ko.md 1.6절.
//
// 공통 규칙(Unicode.h와 같다):
// - 입력은 유효한 UTF-8이어야 한다. 아니면 InvalidArgument다.
// - 입력 상한은 64 MiB다. 넘으면 Overflow다.
// - 결과는 out 뒤에 붙인다. 실패하면 out은 호출 전 내용 그대로다(임시 저장소는 out의 allocator).
namespace rocks {

// 대소문자 규칙이 다른 언어 묶음이다. 목록에 없는 언어는 모두 Root를 쓴다.
enum class CaseMappingLanguage : uint8 {
    // Unicode 기본 규칙이다.
    Root,
    // 터키어(tr)·아제르바이잔어(az): i와 İ, ı와 I가 짝이다.
    Turkic,
    // 리투아니아어(lt): 소문자 i·j·į는 위에 다른 부호가 와도 점을 남긴다.
    Lithuanian,
    // 그리스어(el): 대문자에서 강세를 뺀다.
    Greek,
    // 아르메니아어(hy): 이음 글자 և의 대문자가 ԵՎ다.
    Armenian
};

ROCKS_CORE_API Result<void> TryToUpper(StringView input, CaseMappingLanguage language,
                                       StringBuilderBase& out) noexcept;

ROCKS_CORE_API Result<void> TryToLower(StringView input, CaseMappingLanguage language,
                                       StringBuilderBase& out) noexcept;

} // namespace rocks
