#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <Localization/TextMemory.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/TranslatedTextCheck.h>

// 번역 도구의 검사용 읽기다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — 검사용 읽기, LZ3i1).
// ReadCultureCatalog와 같은 읽기(파일 머리·필드 검사·원문 합치기·키 판정·진단)를 하고 catalog
// 대신 원문 목록과 언어 항목마다의 상태·항목 검사 발견을 돌려준다. text-check·text-accept·
// text-status가 쓴다.
namespace rocks {

// 언어 항목 하나의 상태다.
enum class TextEntryStatus : uint8 {
    Rejected,       // 필드 검사에서 거부했다(진단이 있다)
    NoText,         // 번역이 없다(보통 state: new)
    Duplicate,      // 같은 키가 다른 언어 파일에도 있다(진단이 있다)
    UnknownKey,     // 원문 언어 파일에 없는 키다(진단이 있다)
    SourceRejected, // 원문 항목이 있었지만 필드 검사에서 거부했다(진단이 있다)
    Current,        // 확정했고 translatedFrom이 지금 원문이다
    Stale,          // 확정했지만 원문이 그사이 바뀌었다(실행 중에는 원문이 보인다)
    Unaccepted      // 확정 전이다(accepted가 번역문 해시와 다르거나 없다 — 손으로 고침)
};

// 원문 항목의 args 선언 하나다(이름 — storage를 가리킨다 — 과 형식).
struct TextArgumentInspection {
    StringView name;
    TextArgumentKind kind = TextArgumentKind::Text;
};

// 합친 원문 항목 하나다. 뷰는 TextCatalogInspection::storage를 가리킨다. scope는 그 원문을 처음
// 정의한 파일의 범위다(TextCatalogScope). context는 메타데이터 원문의 문맥, asset·field는 에셋
// 원문의 에셋(`<논리 경로> <AssetId>`)과 에셋 안 자리다(다른 범위면 빈 값 — 7.7절 "LZ5c3b2 구현
// 규칙"). note는 메모(없으면 빈 값), maxChars는 글자 수 한도(0은 없음),
// args 선언은 TextCatalogInspection::arguments의 [firstArgument, firstArgument + argumentCount)
// 구간(적힌 순)이다 — 내보내기(text-export)가 쓴다. file은 TextCatalogInspection::files 색인(그
// 키를 처음 정의한 원문 파일), line·column은 항목 자리다. toolOnly는 도구 모듈만 쓰는 코드
// 문구인지다(그 키가 든 원문 파일이 모두 `use: "tools"` — 게임 쿠킹에 들지 않는다, 7.6절 "LZ5b2b
// 구현 규칙").
struct TextSourceInspection {
    StringView key;
    StringView source;
    StringView note;
    StringView context;
    StringView asset;
    StringView field;
    TextCatalogScope scope = TextCatalogScope::Code;
    bool toolOnly = false;
    uint64 maxChars = 0;
    usize firstArgument = 0;
    usize argumentCount = 0;
    usize file = 0;
    uint32 line = 0;
    uint32 column = 0;
};

// 언어 항목 하나다. 뷰는 TextCatalogInspection::storage를 가리킨다(없는 필드는 빈 값). hasText면
// text 필드가 있고 읽었다(비어 있으면 빈 번역문이다). Rejected 항목(필드 검사 거부)은 key·자리·
// source만 있다(text·translatedFrom·state를 읽기 전에 거부했다). source는
// TextCatalogInspection::sources 색인(원문을 찾지 못했으면 IndexNone), file은 files 색인이다.
// line·column은 항목 자리, textLine·textColumn은 text 필드 자리(text가 없으면 0)다. stale은 text가
// 있고 translatedFrom이 지금 원문과 다른지다 (Unaccepted이면서 stale이면 낡은 원문 위에서 고친
// 것이다). 발견은 findings의 [firstFinding, firstFinding + findingCount) 구간이고 findingErrors는
// 그 가운데 Error 수다. scope는 그 항목이 든 파일의 범위다(Metadata면 글자 그대로 검사했다).
struct TextEntryInspection {
    StringView key;
    StringView text;
    StringView translatedFrom;
    StringView state;
    TextEntryStatus status = TextEntryStatus::Rejected;
    usize source = IndexNone;
    usize file = 0;
    uint32 line = 0;
    uint32 column = 0;
    uint32 textLine = 0;
    uint32 textColumn = 0;
    bool hasText = false;
    bool stale = false;
    TextCatalogScope scope = TextCatalogScope::Code;
    usize firstFinding = 0;
    usize findingCount = 0;
    usize findingErrors = 0;
};

// 항목 검사(7.9절 TranslatedTextChecker)의 발견 하나다. entry는 TextCatalogInspection::entries
// 색인, message는 영어 문장(`text '<키>' …`)이다.
struct TextFindingInspection {
    TextFindingInspection() noexcept : message(TextAllocator()) {
    }

    usize entry = 0;
    TranslatedTextIssue issue = TranslatedTextIssue::InvalidUtf8;
    TextCatalogSeverity severity = TextCatalogSeverity::Error;
    String message;
};

// 검사용 읽기 결과다. diagnostics·omittedDiagnostics·errorCount는 ReadCultureCatalog와 같은
// 뜻이다(항목 검사 발견은 넣지 않는다 — findings에 있다. 확정 전 Warning도 내지 않는다 — 상태로
// 안다). findingErrors는 Error 발견 수다.
struct TextCatalogInspection {
    TextCatalogInspection() noexcept
        : files(TextAllocator()), rejectedFiles(TextAllocator()), sources(TextAllocator()),
          arguments(TextAllocator()), rejectedSources(TextAllocator()), entries(TextAllocator()),
          findings(TextAllocator()), diagnostics(TextAllocator()), storage(TextAllocator()) {
    }

    // 읽은 파일 경로다(원문 언어 파일 → 언어 파일, 읽은 순 — 거부한 파일 포함).
    Array<String> files;
    // 통째로 거부한 파일(크기·문법·머리)의 files 색인이다(읽은 순). 그 파일의 항목은 entries·
    // sources에 없다. 진단 수 한도(omittedDiagnostics)와 상관없이 모두 담는다.
    Array<usize> rejectedFiles;
    // 합친 원문 항목이다(키 byte 순, 키마다 하나 — 필드 검사에서 거부한 원문 항목은 없다).
    Array<TextSourceInspection> sources;
    // 원문 항목의 args 선언이다(원문 순, 원문 안은 적힌 순 — TextSourceInspection이 구간을 가진다).
    Array<TextArgumentInspection> arguments;
    // 필드 검사에서 거부한 원문 항목의 키다(키 byte 순 — 두 원문 파일에서 거부했으면 두 번 있다).
    // 그 키의 언어 항목이 없거나 다른 까닭으로 거부돼도 원문이 거부됐음을 안다.
    Array<StringView> rejectedSources;
    // 언어 항목이다(읽은 순 — 파일 순, 파일 안은 적힌 순).
    Array<TextEntryInspection> entries;
    // 항목 검사 발견이다(항목 순, 항목 안은 규칙 순).
    Array<TextFindingInspection> findings;
    Array<TextCatalogDiagnostic> diagnostics;
    usize omittedDiagnostics = 0;
    usize errorCount = 0;
    usize findingErrors = 0;
    // sources·entries가 가리키는 byte다. 바꾸거나 비우면 뷰가 무효가 되므로 손대지 않는다(결과를
    // 옮기는 것은 된다).
    Array<char> storage;
};

// roots(ReadCultureCatalog와 같은 Localization 폴더 목록 — 앞이 먼저)에서 culture 언어 폴더를
// ReadCultureCatalog와 같은 규칙으로 읽어 항목마다의 상태를 돌려준다(Meta·Assets 하위 폴더도
// 같은 순서로 읽는다 — 결과의 files는 원문 언어 폴더와 그 Meta·Assets를 루트 순으로, 다음
// culture 언어 폴더와 그 Meta·Assets를 루트 순으로 담는다. 키 공간이 틀린 키는 같은 Error 진단을
// 내고 entries에 없고, 원문과 범위가 다른 폴더의 언어 항목은 Rejected다, 7.7절 "LZ5a2c1 구현
// 규칙"·"LZ5c3b2 구현 규칙"). 원문·항목의 범위는 scope, 에셋 원문의 asset·field는
// TextSourceInspection에 담는다. files는 읽을 파일 시스템이다(도구는 platform::PhysicalFileSystem).
// 파일 기억은 쓰지 않는다(디스크 내용 그대로 — 거부한 파일의 항목은 없다). 언어 폴더의 도구 파일
// Retired.json5·Waivers.json5는 읽지 않으므로 결과의 files에도 없다. 결과의 뷰는 결과의 storage에
// 묶인다(결과를 옮겨도 유효, 결과가 사라지면 무효).
//
// 항목 검사는 Current와 Unaccepted 항목을 지금 원문으로 한다(미리보기가 보이는 것, text-accept가
// 확정할 것). Stale 항목은 검사하지 않는다(원문이 보인다). 오류 발견이 있어도 상태는 그대로다.
//
// 오류: culture가 비었거나 원문 언어 폴더(SourceCultureFolder)이거나 pseudo 언어이거나 빈 루트가
// 있으면 InvalidArgument, 같은 키가 원문 파일 둘에서 다른 원문·args·maxChars면 AlreadyExists(두
// 자리를 Error 로그에 남긴다), 폴더 열거·파일 읽기 IO 오류(폴더·파일 없음은 오류가 아니다), 할당
// 실패(기본 문구 allocator면 Fatal). 항목 수 한도(MaxCatalogEntries)는 catalog를 만들지 않으므로
// 보지 않는다. 데이터는 문구 allocator에 둔다. 다른 스레드의 읽기와 동시에 불러도 된다.
//
// 사용 예:
//   auto ko = CultureTag::Parse("ko");
//   auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
//                                        Span<const StringView>(roots), ko.Value());
//   if (inspected) {
//       for (const TextEntryInspection& entry : inspected.Value().entries) {
//           if (entry.status == TextEntryStatus::Unaccepted) { /* text-accept 대상 */ }
//       }
//   }
ROCKS_TEXTCATALOG_API Result<TextCatalogInspection>
InspectCultureFiles(platform::FileSystem& files, Span<const StringView> roots,
                    const CultureTag& culture) noexcept;

} // namespace rocks
