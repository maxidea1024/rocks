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

// 승인한 경고 파일(`<루트>/Content/Localization/<언어>/Waivers.json5`)의 읽기다(Docs/Design/
// Localization 7.7절 "LZ3i 구현 규칙" — `--strict`와 Waivers, LZ3i3). 실행 중 읽기는 이 파일을
// 건너뛰고 번역 도구(text-check)만 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 승인의 원문 revision 글자 수다(CodeTextSourceRevision을 소문자 16진수로 — 앞의 0도 적는다).
inline constexpr usize TextWaiverRevisionChars = 16;

// 원문 revision의 승인 파일 글자다.
struct TextWaiverRevision {
    char hex[TextWaiverRevisionChars] = {};

    StringView View() const noexcept {
        return StringView(hex, TextWaiverRevisionChars);
    }
};

// revision을 승인 파일에 적는 글자(소문자 16진수 16자)로 바꾼다. 할당하지 않는다.
//
// 사용 예:
//   const TextWaiverRevision text = FormatTextWaiverRevision(CodeTextSourceRevision(source));
TextWaiverRevision FormatTextWaiverRevision(uint64 revision) noexcept;

// 소문자 16진수 16자(FormatTextWaiverRevision의 글자)를 revision으로 읽는다. 꼴이 아니면 거짓이고
// out은 그대로다(승인 파일·내보내기 기록·PO 보조 지문이 쓴다).
bool ParseTextWaiverRevision(StringView text, uint64& out) noexcept;

// 소문자 16진수 8자(TextAcceptanceHash의 글자)를 확정 해시로 읽는다. 꼴이 아니면 거짓이고 out은
// 그대로일 수도, 일부 바뀌었을 수도 있다(거짓이면 쓰지 않는다).
bool ParseTextAcceptance(StringView text, TextAcceptance& out) noexcept;

// 승인 하나다: (key, issue)의 Warning 발견을 원문 revision이 sourceRevision이고 번역문 확정
// 해시가 translation일 때 끈다. scope는 승인 파일이 든 폴더의 범위다(그 범위의 항목만 끈다 —
// 7.7절 "LZ5c3b2 구현 규칙"). file은 TextWaiverSet::files 색인, line·column은 종류 항목의 자리다.
struct TextWaiver {
    TextWaiver() noexcept : key(TextAllocator()), reason(TextAllocator()) {
    }

    String key;
    TranslatedTextIssue issue = TranslatedTextIssue::InvalidUtf8;
    TextCatalogScope scope = TextCatalogScope::Code;
    uint64 sourceRevision = 0;
    TextAcceptance translation;
    String reason;
    usize file = 0;
    uint32 line = 0;
    uint32 column = 0;
};

// 한 언어의 모든 루트 Waivers 파일을 읽은 결과다. waivers는 (키 byte, 종류) 순이고 쓸 수 있는
// 것만 담는다(오류 난 항목과 두 자리에 있는 (키, 종류)는 뺐다 — 진단이 있다). diagnostics는 모두
// Error이고 MaxTextCatalogDiagnostics개까지다(넘친 수는 omittedDiagnostics).
struct TextWaiverSet {
    TextWaiverSet() noexcept
        : files(TextAllocator()), waivers(TextAllocator()), diagnostics(TextAllocator()),
          failedPath(TextAllocator()) {
    }

    // (key, issue) 승인의 waivers 색인이다(없으면 IndexNone).
    usize Find(StringView key, TranslatedTextIssue issue) const noexcept;

    // 읽은 파일 경로다(루트 순 — 있는 것만).
    Array<String> files;
    Array<TextWaiver> waivers;
    Array<TextCatalogDiagnostic> diagnostics;
    usize omittedDiagnostics = 0;
    // 읽기가 IO 오류로 실패했을 때 그 파일 경로다(아니면 빈 값).
    String failedPath;
};

// localizationFolders(루트마다의 Localization 폴더 — 앞이 먼저)의 culture 언어 폴더에서
// Waivers.json5와 그 Meta·Assets 하위 폴더의 Waivers.json5(루트 안은 언어 폴더 → Meta → Assets —
// 메타데이터·에셋 키는 TextId 표준형이라 코드 문구 키와 겹치지 않아 한 집합으로 합친다)를 읽어
// out을 채운다(out을 먼저 비운다). 파일이 없으면 승인이 없다. 파일 오류(파싱, 머리 — format
// 1·culture가 정규화해 폴더와 같음·waivers 객체·다른 최상위 필드 없음)는 진단을 내고 파일 전체를
// 쓰지 않는다. 항목 오류(폴더에 맞지 않는 키 — 언어 폴더는 코드 문구 키, Meta·Assets는 TextId
// 표준형 —, 객체가 아닌 키·종류 항목, 빈 종류 객체, 모르는 종류, Error 종류, 다른 필드, 없는 필드,
// sourceRevision이 소문자 16진수 16자가 아님, translation이 소문자 16진수 8자가 아님, reason이
// 문자열이 아니거나 공백뿐)는 진단을 내고 그 항목을 쓰지 않는다. 같은 (키, 종류)가 두 자리에
// 있으면(키와 종류를 읽은 항목이면 오류 난 사본도 센다) 자리마다 진단을 내고 어느 것도 쓰지 않는다.
// 오류: culture가 비었거나 원문 언어 폴더면 InvalidArgument, 파일 읽기 IO 오류(out.failedPath가 그
// 경로 — 파일 크기가 MaxTextCatalogFileBytes를 넘으면 진단), 할당 실패.
Result<void> ReadTextWaivers(platform::FileSystem& files,
                             Span<const StringView> localizationFolders, const CultureTag& culture,
                             TextWaiverSet& out) noexcept;

} // namespace rocks
