#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <LocalizationTools/PreparedTextCatalogs.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>

// 번역 파일(JSON5)에서 쿠킹한 이진 catalog를 만든다(Docs/Design/Localization 7.6절 "LZ5b2a 구현
// 규칙"). 원문 언어 catalog `en.textcat`(코드 키 표 — 코드 문구 등록부를 채운다)과 언어마다
// `<언어>.textcat`을 한 폴더에 쓴다. 실행 중에는 TextService의 쿠킹 방식(TextServiceDesc::
// cookedFolder)이 이 폴더를 읽는다. text-cook 명령은 CookTextCatalogs를,
// asset-cook(GameTextCook.h)은 에셋 게시 앞뒤로 나눠 PrepareTextCatalogs와 WriteTextCatalogs를
// 부른다.
namespace rocks {

// 쿠킹 입력이다(모두 빌림 — 호출 동안 살아 있다).
struct TextCookDesc {
    // 읽고 쓸 파일 시스템이다. nullptr이면 platform::PhysicalFileSystem()이다.
    platform::FileSystem* files = nullptr;
    // Localization 폴더 목록이다(ReadCultureCatalog의 roots — 엔진·프로젝트·플러그인 순으로 앞이
    // 먼저).
    Span<const StringView> roots;
    // 넣을 domain(번역 파일 이름)이다(TextCatalogReadScope::domains 규칙 — byte 순 엄격 증가). 비면
    // 모든 domain이다. 메타데이터(Meta)는 언제나 넣지 않고, 도구 모듈의 문구는 toolTexts도 참이어야
    // 넣는다(domain을 골라도 같다).
    Span<const StringView> domains;
    // 참이면 도구 모듈의 코드 문구도 넣는다. 게임 쿠킹은 거짓이다(TextCatalogReadScope::toolTexts —
    // 7.6절 "LZ5b2b 구현 규칙").
    bool toolTexts = false;
    // 쿠킹할 언어다(정규화 태그, 원문 언어 en·pseudo 아님, 같은 언어 두 번 아님). 순서는 상관없다
    // (태그 byte 순으로 읽고 쓴다). 비어도 en.textcat은 쓴다.
    Span<const CultureTag> cultures;
    // 출력 폴더다(없으면 만든다). 바로 아래 `.textcat`만 다룬다. PrepareTextCatalogs는 보지 않는다.
    StringView outputFolder;
};

// 쿠킹 결과다. 진단은 원문 → 언어(태그 byte 순) 순이고 같은 진단(무게·파일·행·열·메시지 —
// 원문 파일 진단은 언어마다 다시 나온다)은 이미 담은 것과 견주어 한 번만 담고 센다.
// MaxTextCatalogDiagnostics를 넘는 진단은 omittedDiagnostics로 센다(errorCount에는 든다 — 상한을
// 넘은 뒤의 진단과 읽기 함수가 생략한 진단은 견줄 수 없어 언어마다 다시 셀 수 있다). errorCount가
// 0이 아니면 아무 파일도 쓰거나 지우지 않았다.
struct TextCookResult {
    ROCKS_LOCALIZATIONTOOLS_API TextCookResult() noexcept;

    Array<TextCatalogDiagnostic> diagnostics;
    usize omittedDiagnostics = 0;
    // Error 진단 수다(담지 못한 것 포함).
    usize errorCount = 0;
    // 쓴 파일 경로다(en.textcat 다음 언어 태그 byte 순).
    Array<String> written;
    // 지난 쿠킹이 남긴 `.textcat` 가운데 이번에 지운 경로다(이름 byte 순 — 목록과 지우기 사이에
    // 사라진 파일은 없다).
    Array<String> removed;
    // written 가운데 교체는 보이지만 디렉터리 동기화를 확인하지 못한 경로다(WriteFileAtomically의
    // notDurable — 부르는 쪽이 경고한다). 이번에 만든 출력 폴더의 이름을 확인하지 못했으면 그
    // 폴더도 담는다.
    Array<String> notDurable;
};

// desc대로 쿠킹해 out을 채운다(out은 먼저 비운다). 차례: 인자 검사 → 원문 읽기(ReadSourceTexts) →
// 언어마다 읽기(ReadCultureCatalog — Accepted, Meta 없음, 낡은 번역 없음) → 오류 진단이 없으면 모든
// catalog byte를 만든 뒤 en.textcat·언어 파일을 WriteFileAtomically로 쓰고 폴더의 다른 `.textcat`을
// 지운다. 쓰기는 결정적이다(같은 입력 → 같은 byte).
//
// 오류 진단(번역 파일 거부·항목 검사 Error·원문에 없는 키 등)은 실패가 아니다 — out.errorCount로
// 알리고 파일은 그대로다(쿠킹은 실패한 것이다 — 7.6절 "오류가 하나라도 있으면 쿠킹이 실패").
//
// 오류(Result 실패): 빈 roots·빈 root·빈 outputFolder, 원문 언어(en)·pseudo 언어인 culture, 같은
// culture 두 번, domains 규칙 위반 InvalidArgument. 읽기 함수의 실패(같은 키 다른 원문
// AlreadyExists, IO 오류, 한도 CapacityExceeded), WriteCatalogBinary의 CapacityExceeded, 폴더
// 만들기·쓰기·지우기 IO 오류(그때까지 쓴 파일은 새 것이다 — 다시 쿠킹한다), 할당 실패(문구
// allocator — ScopedTextAllocatorOverride 아래에서만, 기본은 Fatal).
//
// 사용 예:
//   const StringView roots[] = {"Engine/Content/Localization", "Game/Content/Localization"};
//   auto ko = CultureTag::Parse("ko");
//   const CultureTag cultures[] = {ko.Value()};
//   TextCookDesc desc;
//   desc.roots = Span<const StringView>(roots);
//   desc.cultures = Span<const CultureTag>(cultures);
//   desc.outputFolder = "Saved/Cooked/Windows/Localization";
//   TextCookResult result;
//   if (auto cooked = CookTextCatalogs(desc, result); !cooked) { return cooked; }
//   if (result.errorCount != 0) { /* result.diagnostics를 보이고 실패 */ }
//
// 수명: desc가 빌린 값은 호출 동안만 쓴다. out의 데이터는 문구 allocator(TextAllocator)에 둔다.
ROCKS_LOCALIZATIONTOOLS_API Result<void> CookTextCatalogs(const TextCookDesc& desc,
                                                          TextCookResult& out) noexcept;

// CookTextCatalogs의 앞 반이다: 번역 파일을 읽고 검사해 쓸 내용을 prepared에 만들고 진단을 out에
// 담는다. 파일은 쓰지 않는다. 다른 산출물을 게시하기 전에 번역 오류를 알아야 하는 쿠킹이 쓴다.
// prepared와 out은 먼저 비운다. out.errorCount가 0이 아니면 prepared는 비어 있다(쓰지 않는다).
//
// 오류(Result 실패 — prepared는 비어 있다): CookTextCatalogs의 인자·읽기·catalog 만들기 오류와 같다
// (outputFolder는 보지 않는다).
//
// 사용 예:
//   PreparedTextCatalogs prepared;
//   TextCookResult result;
//   if (auto made = PrepareTextCatalogs(desc, prepared, result); !made) { return made; }
//   if (result.errorCount != 0) { /* 실패 — 아무것도 게시하지 않는다 */ }
//   // … 다른 산출물 게시 …
//   if (auto written = WriteTextCatalogs(files, prepared, folder, result); !written) { … }
ROCKS_LOCALIZATIONTOOLS_API Result<void> PrepareTextCatalogs(const TextCookDesc& desc,
                                                             PreparedTextCatalogs& prepared,
                                                             TextCookResult& out) noexcept;

// CookTextCatalogs의 뒤 반이다: prepared를 outputFolder(없으면 만든다)에 쓰고 폴더의 다른
// `.textcat`을 지운다. out의 written·removed·notDurable을 새로 채운다(진단은 그대로 둔다). files는
// 호출 동안만 빌린다.
//
// 오류: 빈 outputFolder, 빈 prepared(준비하지 않았거나 오류가 있던 쿠킹) InvalidArgument, 폴더
// 만들기·쓰기·지우기 IO 오류(그때까지 쓴 파일은 새 것이다 — 다시 쿠킹한다), 할당 실패.
ROCKS_LOCALIZATIONTOOLS_API Result<void> WriteTextCatalogs(platform::FileSystem& files,
                                                           const PreparedTextCatalogs& prepared,
                                                           StringView outputFolder,
                                                           TextCookResult& out) noexcept;

} // namespace rocks
