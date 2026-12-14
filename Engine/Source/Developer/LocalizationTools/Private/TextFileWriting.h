#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

// 번역 파일 쓰기의 공용 부분이다(Docs/Design/Localization 7.2절 파일 모양, 7.7절 "LZ3i 구현
// 규칙" — text-accept). text-sync와 text-accept가 같은 모양(머리 순서, 항목 필드 순서)으로 쓰도록
// 한 곳에 둔다. 모듈 안에서만 쓴다.
namespace rocks {

// 파일 머리·항목 필드 이름이다(7.2절).
inline constexpr StringView TextFileFormatField = "format";
inline constexpr StringView TextFileCultureField = "culture";
inline constexpr StringView TextFileDomainField = "domain";
inline constexpr StringView TextFileTextsField = "texts";
inline constexpr StringView TextFileTextField = "text";
inline constexpr StringView TextFileTranslatedFromField = "translatedFrom";
inline constexpr StringView TextFileStateField = "state";
inline constexpr StringView TextFileAcceptedField = "accepted";

// 언어 항목에서 정한 순서로 먼저 쓰는 필드다(나머지는 이름 순).
inline constexpr StringView TextLanguageFieldOrder[] = {
    TextFileTextField, TextFileTranslatedFromField, TextFileStateField, TextFileAcceptedField};

// 항목 필드 하나를 문자열 값으로 바꿔 쓴다(order에 있는 필드만 — 항목에 없어도 쓴다).
struct TextFieldOverride {
    StringView field;
    StringView value;
};

// 파일 머리(`format`·`culture`·`domain` — domain이 비면 빼고)를 쓰고 entriesField 객체를 연다.
// 오류: 쓰기(할당) 실패.
Result<void> BeginTextFile(JsonWriter& writer, StringView culture, StringView domain,
                           StringView entriesField) noexcept;

// BeginTextFile이 연 두 객체를 닫고 끝낸다. 오류: 쓰기 실패.
Result<void> EndTextFile(JsonWriter& writer) noexcept;

// 항목 객체 value의 필드를 쓴다: order 순(overrides의 값이 먼저 — 없으면 value의 필드, 둘 다 없으면
// 쓰지 않음), 다음 order·skip에 없는 나머지 필드를 이름 byte 순으로. value가 없으면(무효)
// overrides만 쓴다. allocator는 나머지 필드 순서를 정할 임시 배열에 쓴다. 오류: 쓰기·할당 실패.
//
// 사용 예:
//   const TextFieldOverride state[] = {{TextFileStateField, "new"}};
//   WriteTextEntryFields(writer, entry, Span<const StringView>(TextLanguageFieldOrder),
//                        Span<const TextFieldOverride>(state), {}, allocator);
Result<void> WriteTextEntryFields(JsonWriter& writer, JsonValue value, Span<const StringView> order,
                                  Span<const TextFieldOverride> overrides,
                                  Span<const StringView> skip, Allocator& allocator) noexcept;

} // namespace rocks
