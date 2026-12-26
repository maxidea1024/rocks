#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>

// 번역문을 언어 파일에 확정해 쓰는 공용 부분이다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙"
// — text-import, 7.10절 "LZ18a 구현 규칙" — 번역 패널의 작업 모델). 대상 파일 정하기, 다시 읽은
// 항목이 검사 때와 같은지 보기, 확정 필드 만들기를 한 곳에 둔다. 모듈 안에서만 쓴다.
namespace rocks {

// path(`/`로 나눈다)의 마지막 `/` 앞이다(없으면 빈 값).
StringView TextPathFolder(StringView path) noexcept;

// path(`/`로 나눈다)의 마지막 `/` 뒤다(없으면 path 전체).
StringView TextPathName(StringView path) noexcept;

// 통째로 거부된(크기·문법·머리) 언어 파일이 있는 범위다. 그 파일에 항목이 있을 수 있으므로 같은
// 범위의 새 항목을 쓰면 고친 뒤 언어 파일 사이 중복이 된다(7.7절 판정 6).
struct RejectedTextScopes {
    bool code = false;
    bool metadata = false;
    bool assets = false;

    bool Contains(TextCatalogScope scope) const noexcept;
};

// inspection의 거부 파일을 범위별로 모은다(Meta 파일은 메타데이터만, Assets 파일은 에셋 문구만,
// 언어 폴더 파일은 코드 문구만 담는다). 원문 언어 파일은 세지 않는다.
RejectedTextScopes FindRejectedTextScopes(const TextCatalogInspection& inspection,
                                          const CultureTag& culture) noexcept;

// 원문 source(inspection.sources 색인)의 번역을 쓸 언어 파일 경로를 out에 덧붙인다. entry(언어 항목
// 색인)가 있으면 그 파일이고, IndexNone이면 원문 파일과 같은 루트·domain의 언어 파일이다
// (메타데이터는 `<언어>/Meta/<모듈>.json5`, 에셋은 `<언어>/Assets/<폴더>.json5`). folders는 검사에
// 쓴 Localization 폴더이고 cultureFolders는 그 폴더마다 언어 폴더가 있는지다(같은 수). 돌려준 값이
// 비어 있지 않으면 언어 폴더가 없는 Localization 폴더다 — out은 그대로다. 원문 파일이 folders
// 밖이면 계약 위반(Fatal)이다. 오류: 할당 실패.
Result<StringView> AppendTextEntryPath(const TextCatalogInspection& inspection, usize source,
                                       usize entry, Span<const StringView> folders,
                                       Span<const bool> cultureFolders, const CultureTag& culture,
                                       StringBuilderBase& out) noexcept;

// 검사 때 읽은 파일인지다(아니면 새로 만드는 파일이다).
bool IsInspectedTextFile(const TextCatalogInspection& inspection, StringView path) noexcept;

// 다시 읽은 texts(무효면 파일이 없다)의 key 항목이 검사 때와 같은지다. entry가 nullptr이면 그때도
// 없던 항목이다. text·translatedFrom·state를 견준다(없음은 빈 값 — translatedFrom은 text가 있을
// 때만 읽었다).
bool IsSameTextEntry(JsonValue texts, StringView key, const TextEntryInspection* entry) noexcept;

// 쓸 항목 하나다. 뷰는 빌린 것이다. clear면 번역을 지운다(state: new — text·translatedFrom·
// accepted를 뺀다), 아니면 text를 지금 원문 source 위에서 state로 확정한다.
struct TextEntryWrite {
    StringView key;
    StringView source;
    StringView text;
    StringView state;
    bool clear = false;
};

// writes(키 byte 순, 같은 키 없음)를 바꾼 언어 파일 내용을 out에 만든다. 다른 항목과 다른 필드는
// 그대로다. 오류: BuildTextFile과 같다(다시 쓸 수 없는 값 InvalidArgument, 할당 실패).
Result<void> BuildTextEntryFile(StringView culture, StringView domain, JsonValue texts,
                                Span<const TextEntryWrite> writes, StringBuilderBase& out,
                                Allocator& allocator) noexcept;

// 새 언어 파일 path를 쓸 폴더를 갖춘다. Meta·Assets 파일이면 그 하위 폴더 한 단계만 만들고(이미
// 있으면 성공), 코드 문구 파일이면 언어 폴더가 있는지만 본다. 언어 폴더는 만들지 않는다 — 없으면 그
// IO 상태(없음)를 돌려준다(언어를 더하는 것은 번역 정책의 결정이다).
platform::FileStatus PrepareTextFolder(platform::FileSystem& files, StringView path,
                                       TextCatalogScope scope) noexcept;

} // namespace rocks
