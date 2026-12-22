#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <Platform/File.h>

// 번역 파일 쓰기의 공용 부분이다(Docs/Design/Localization 7.2절 파일 모양, 7.7절 "LZ3i 구현
// 규칙" — text-accept, "LZ3j 구현 규칙" — text-import). text-sync·text-accept·text-import가 같은
// 모양(머리 순서, 항목 필드 순서)으로 쓰도록 한 곳에 둔다. 모듈 안에서만 쓴다.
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
// 코드 범위 원문 언어 파일 머리의 선택 필드다(값은 TextCatalogUseTools).
inline constexpr StringView TextFileUseField = "use";

// 언어 항목에서 정한 순서로 먼저 쓰는 필드다(나머지는 이름 순).
inline constexpr StringView TextLanguageFieldOrder[] = {
    TextFileTextField, TextFileTranslatedFromField, TextFileStateField, TextFileAcceptedField};

// 항목 필드 하나를 문자열 값으로 바꿔 쓴다(order에 있는 필드만 — 항목에 없어도 쓴다).
struct TextFieldOverride {
    StringView field;
    StringView value;
};

// 파일 머리(`format`·`culture`·`domain`·`use` — domain·use가 비면 빼고)를 쓰고 entriesField 객체를
// 연다. use는 도구 모듈의 원문 언어 파일만 갖는다(TextCatalogUseTools — 7.6절 "LZ5b2b 구현 규칙").
// 오류: 쓰기(할당) 실패.
Result<void> BeginTextFile(JsonWriter& writer, StringView culture, StringView domain,
                           StringView use, StringView entriesField) noexcept;

// BeginTextFile이 연 두 객체를 닫고 끝낸다. 오류: 쓰기 실패.
Result<void> EndTextFile(JsonWriter& writer) noexcept;

// 항목 객체 value의 필드를 쓴다: order 순(overrides의 값이 먼저 — 없으면 value의 필드, 둘 다 없거나
// skip에 있으면 쓰지 않음), 다음 order·skip에 없는 나머지 필드를 이름 byte 순으로. value가
// 없으면(무효) overrides만 쓴다. allocator는 나머지 필드 순서를 정할 임시 배열에 쓴다. 오류:
// 쓰기·할당 실패.
//
// 사용 예:
//   const TextFieldOverride state[] = {{TextFileStateField, TextCatalogStateNew}};
//   WriteTextEntryFields(writer, entry, Span<const StringView>(TextLanguageFieldOrder),
//                        Span<const TextFieldOverride>(state), {}, allocator);
Result<void> WriteTextEntryFields(JsonWriter& writer, JsonValue value, Span<const StringView> order,
                                  Span<const TextFieldOverride> overrides,
                                  Span<const StringView> skip, Allocator& allocator) noexcept;

// 언어 파일 다시 읽기의 결과다.
enum class TextFileReadBack : uint8 {
    Missing, // 파일이 없다
    Changed, // 크기 초과·파싱 실패·머리 규칙 위반(검사 때와 달라졌다)
    Usable   // 머리 규칙을 지킨다(domain·texts를 채웠다)
};

// path의 파일 이름에서 `.json5`를 뺀 것이다(언어 파일의 domain과 같아야 한다). path는 `/`로
// 나눈다.
StringView TextFileStem(StringView path) noexcept;

// 쓰기 직전에 언어 파일 path를 다시 읽는다(text-accept·text-import — 검사 뒤에 바뀌었는지 본다).
// 머리 규칙은 검사 때와 같다: 최상위 필드가 format·culture·domain·texts 넷, format 1, culture를
// 정규화하면 culture, domain이 TextFileStem(path), texts가 객체. bytes·document는 읽은 내용을
// 담고 domain·texts는 document를 가리킨다(Usable일 때만 채운다). 오류: IO 실패(없음 제외 — 부른
// 쪽이 경로를 붙인다)·할당 실패.
Result<TextFileReadBack> ReadBackTextFile(platform::FileSystem& files, StringView path,
                                          const CultureTag& culture, Array<uint8>& bytes,
                                          JsonDocument& document, JsonValue& domain,
                                          JsonValue& texts) noexcept;

// 언어 항목 하나의 바꿈이다: key 항목에 overrides를 쓰고 skip 필드를 뺀다. 뷰는 빌린 것이다.
struct TextEntryEdit {
    StringView key;
    Span<const TextFieldOverride> overrides;
    Span<const StringView> skip;
};

// 언어 파일 내용을 out에 만든다(text-sync와 같은 모양). texts(객체 — 무효면 새 파일)의 항목과
// edits를 키 byte 순으로 합친다. edits의 키가 texts에 있으면 그 항목에 바꿈을 적용하고, 없으면
// overrides만으로 새 항목을 쓴다. 나머지 항목은 그대로다. edits는 키 byte 순이고 같은 키가 없어야
// 하며, 바꿀 항목은 객체여야 한다(어기면 계약 위반 — Fatal). 오류: 다시 쓸 수 없는 값(NaN·
// Infinity·너무 깊은 중첩) InvalidArgument, 쓰기·할당 실패.
//
// 사용 예:
//   const TextFieldOverride fields[] = {{TextFileStateField, TextCatalogStateNew}};
//   const TextEntryEdit edits[] = {{"Menu.Open", Span<const TextFieldOverride>(fields), {}}};
//   BuildTextFile("ko", "Menu", texts, Span<const TextEntryEdit>(edits), out, allocator);
Result<void> BuildTextFile(StringView culture, StringView domain, JsonValue texts,
                           Span<const TextEntryEdit> edits, StringBuilderBase& out,
                           Allocator& allocator) noexcept;

} // namespace rocks
