#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Catalog.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>
#include <Platform/File.h>

// 번역 파일(JSON5) 읽기다(Docs/Design/Localization 7.2절 "실행 중 읽기", LZ3c1). 개발 빌드가
// Localization 폴더의 원문 언어 파일과 언어 파일을 바로 읽어 언어 폴더 하나의 CatalogSnapshot을
// 만든다. 출시 빌드는 이진 catalog를 읽는다(7.6절).
namespace rocks {

// 원문 언어 폴더 이름이다(원문 언어 태그와 같다). 원문 언어는 catalog가 없다(문구의 원문이 곧
// 표시 문구다).
inline constexpr StringView SourceCultureFolder = SourceTextCulture;

// 번역 파일 이름 끝이다(대소문자 구분).
inline constexpr StringView TextCatalogFileExtension = ".json5";

// 언어 폴더의 도구 파일 이름(확장자 뺀 것)이다(7.1절 — 버린 번역·승인한 경고). 실행 중 읽기는 이
// 파일을 언어 파일로 읽지 않고, text-sync는 이 이름의 domain을 받지 않는다.
inline constexpr StringView TextCatalogRetiredStem = "Retired";
inline constexpr StringView TextCatalogWaiversStem = "Waivers";

// 리플렉션 메타데이터 문구의 하위 폴더 이름이다(7.1절 — `en/Meta/<모듈>.json5`,
// `<언어>/Meta/<모듈>.json5`). 키는 TextId 표준형(TryParseMetadataTextKey)이고 코드 문구와 키
// 공간이 따로다. 그 안의 Retired·Waivers도 메타데이터 몫이다.
inline constexpr StringView TextCatalogMetadataFolder = "Meta";

// 에셋 문구의 하위 폴더 이름이다(7.1절 — `en/Assets/<Content 아래 첫 폴더>.json5`,
// `<언어>/Assets/<폴더>.json5`). 키는 TextId 표준형이고 메타데이터와 꼴이 같지만 폴더로 나뉜다.
// 그 안의 Retired·Waivers도 에셋 몫이다. ReadCultureCatalog가 읽는다(7.2절 "LZ5c3b1 구현 규칙").
inline constexpr StringView TextCatalogAssetsFolder = "Assets";

// 마운트 바로 아래 에셋(Content 아래 폴더가 없는 에셋)의 문구 파일 이름이다
// (`en/Assets/_Root.json5`). 다른 Assets 파일 이름은 논리 경로 구성 요소(ValidateNameComponent)다 —
// 구성 요소는 `_`로 시작할 수 없어 이 이름과 겹치지 않는다.
inline constexpr StringView TextCatalogAssetsRootStem = "_Root";

// 번역 파일 범위다(7.2절). Code는 언어 폴더 바로 아래 코드 문구(키는 코드 문구 키), Metadata는
// `Meta`의 리플렉션 메타데이터 문구(키는 TextId 표준형, 서식이 아니다), Assets는 `Assets`의 에셋
// 문구(키는 TextId 표준형, 서식)다. 검사용 읽기의 원문·항목(TextSourceInspection·
// TextEntryInspection)이 담고 도구가 범위별 규칙(출시 문·영역·내보내기 차례)을 고른다.
enum class TextCatalogScope : uint8 {
    Code,
    Metadata,
    Assets
};

// 범위의 하위 폴더 이름이다(Code는 빈 값 — 언어 폴더 바로 아래). 경로는
// `<루트>/<언어>[/<하위 폴더>]/<이름>.json5`다.
//
// 사용 예:
//   const StringView subfolder = TextCatalogScopeFolder(TextCatalogScope::Assets); // "Assets"
//
// 돌려준 값은 정적 문자열이라 수명 제한이 없다.
inline constexpr StringView TextCatalogScopeFolder(TextCatalogScope scope) noexcept {
    switch (scope) {
    case TextCatalogScope::Metadata:
        return TextCatalogMetadataFolder;
    case TextCatalogScope::Assets:
        return TextCatalogAssetsFolder;
    case TextCatalogScope::Code:
        break;
    }

    return StringView();
}

// 원문이 바뀌거나 이름이 바뀐 항목에 text-sync가 붙이는 확인 요청 state다(7.2절). 출시 문
// (`text-check --strict`)은 이 state의 확정 항목을 받지 않는다.
inline constexpr StringView TextCatalogStateNeedsReview = "needs-review";

// 확정한 항목의 state(번역함·검토함)다(7.2절 — text-accept가 translated를 쓴다).
inline constexpr StringView TextCatalogStateTranslated = "translated";
inline constexpr StringView TextCatalogStateReviewed = "reviewed";

// 번역이 없는 항목의 state다(7.2절 — text-sync가 새 키에, text-import `--allow-clear`가 지운 항목에
// 쓴다).
inline constexpr StringView TextCatalogStateNew = "new";

// 도구 모듈(Developer·Editor·Programs) 문구인 원문 언어 파일의 머리 `use` 값이다(Docs/Design/
// Localization 7.6절 "LZ5b2b 구현 규칙"). 게임 모듈의 파일에는 `use`가 없다. text-sync가 적고,
// 쿠킹은 TextCatalogReadScope::toolTexts로 이 파일의 문구를 뺀다.
inline constexpr StringView TextCatalogUseTools = "tools";

// 지원하는 번역 파일 판(`format`)이다.
inline constexpr int64 TextCatalogFileFormat = 1;

// 확정 해시(`accepted`)의 글자 수다 — BLAKE3의 앞 4 byte를 소문자 16진수로.
inline constexpr usize TextAcceptanceHashChars = 8;

// 번역 파일 하나의 최대 byte 수다. 넘으면 그 파일을 거부한다.
inline constexpr uint64 MaxTextCatalogFileBytes = 64ull * 1024 * 1024;

// 읽기 한 번이 담는 진단의 최대 수다. 넘친 진단은 TextCatalogReadResult::omittedDiagnostics로 센다.
inline constexpr usize MaxTextCatalogDiagnostics = 1024;

// 확정 해시 글자다(`accepted` 값과 비교한다).
struct TextAcceptance {
    char hex[TextAcceptanceHashChars] = {};

    StringView View() const noexcept {
        return StringView(hex, TextAcceptanceHashChars);
    }
};

// 번역문 text의 확정 해시다: text UTF-8 byte의 BLAKE3 앞 4 byte를 소문자 16진수 8자로. 번역 도구
// (text-accept — 7.2절)가 같은 값을 `accepted`에 적는다. 할당하지 않는다.
//
// 사용 예:
//   const bool accepted = TextAcceptanceHash(text).View() == acceptedField;
ROCKS_TEXTCATALOG_API TextAcceptance TextAcceptanceHash(StringView text) noexcept;

// 확정 전 항목(`accepted`가 번역문 해시와 다르거나 없음)을 어떻게 다룰지다.
enum class TextCatalogReadMode : uint8 {
    // 개발 빌드 미리보기(7.8절): 확정 전 항목을 지금 원문의 revision으로 넣어 바로 보인다.
    Preview,
    // 도구·쿠킹 입력: 확정 전 항목을 넣지 않고 Warning 진단을 낸다.
    Accepted
};

// name이 번역 파일 domain 이름 문법인지다(ASCII 글자·숫자·`_`·`-`·`.`, `.`로 시작하지 않음, 비어
// 있지 않음 — text-sync가 만드는 domain 이름, 7.3절). 예: "UiCore" 참, ".hidden"·"Ui Core" 거짓.
ROCKS_TEXTCATALOG_API bool IsValidTextCatalogDomain(StringView name) noexcept;

// 읽을 범위다(Docs/Design/Localization 7.6절 "LZ5b2a 구현 규칙" — 쿠킹이 쓴다). 기본값은 모든
// 파일·지금 동작 그대로다.
//
// 사용 예(쿠킹 — 메타데이터 없이, 고른 domain의 지금 원문 번역만):
//   const StringView domains[] = {"Engine", "UiCore"};
//   TextCatalogReadScope scope;
//   scope.metadata = false;
//   scope.currentOnly = true;
//   scope.domains = Span<const StringView>(domains);
//   auto read = ReadCultureCatalog(files, roots, culture, TextCatalogReadMode::Accepted, nullptr,
//                                  scope);
//
// 수명: domains는 읽는 동안만 빌린다.
struct TextCatalogReadScope {
    // 거짓이면 `Meta` 하위 폴더를 읽지 않는다(ReadSourceTexts는 원래 읽지 않는다).
    bool metadata = true;
    // 거짓이면 `Assets` 하위 폴더(에셋 문구)를 읽지 않는다(ReadSourceTexts는 원래 읽지 않는다).
    bool assets = true;
    // 참이면 확정한 번역 가운데 translatedFrom이 지금 원문과 다른 것(낡은 번역)을 catalog에 넣지
    // 않는다(진단 없음 — UE GenerateTextLocalizationResource의 AllowStaleTranslations 없음과 같다).
    // Preview 방식의 확정 전 항목은 늘 지금 원문이라 상관없다. ReadSourceTexts는 보지 않는다.
    bool currentOnly = false;
    // 거짓이면 도구 모듈의 코드 문구(원문 언어 파일 머리가 `use: "tools"` — TextCatalogUseTools)를
    // 넣지 않는다(게임 쿠킹 — 7.6절 "LZ5b2b 구현 규칙"). 파일이 아니라 키로 뺀다: 도구 문구의
    // 번역은 어느 언어 파일에 있어도 진단·항목 검사 없이 빠진다. 같은 키가 게임 모듈의 원문
    // 파일에도 있으면 넣는다. 파일·필드 오류와 언어 파일 사이 같은 키는 도구 문구에서도 진단을
    // 낸다. Meta·Assets는 상관없다.
    bool toolTexts = true;
    // 비어 있지 않으면 파일 이름(확장자 뺀 것 — 파일 머리 domain)이 이 안에 있는 파일만 연다(원문
    // 언어 파일·언어 파일·Meta·Assets 모두 — 비ASCII Assets 파일 이름은 domain 문법이 아니므로
    // 고르면 열리지 않는다). byte 순 엄격 증가이고 이름마다 domain 문법(ASCII 글자·숫자·
    // `_`·`-`·`.`, `.`로 시작하지 않음, 비어 있지 않음)이어야 한다 — 어기면 읽기가 InvalidArgument.
    Span<const StringView> domains;
};

// 진단의 무게다. Error는 그 파일이나 항목을 catalog에 넣지 않았다는 뜻이고 읽기 자체는 성공이다.
enum class TextCatalogSeverity : uint8 {
    Warning, // 읽었지만 알릴 것(확정 전 항목을 뺌 등)
    Error    // 파일이나 항목을 거부했다(나머지는 읽었다)
};

// 진단 하나다. file은 읽은 파일 경로, line·column은 1부터다(둘 다 0이면 파일 전체 — 크기 초과,
// 읽는 중 사라짐). message는 영어다.
struct TextCatalogDiagnostic {
    TextCatalogDiagnostic() noexcept : file(TextAllocator()), message(TextAllocator()) {
    }

    TextCatalogSeverity severity = TextCatalogSeverity::Error;
    String file;
    uint32 line = 0;
    uint32 column = 0;
    String message;
    // 파일 전체를 거부한 진단이다(크기 초과, JSON5 문법, 파일 머리 — 8.3절 "파일 감시와
    // 재게시"). 화면 알림(TextService::OnFileRejected)의 원천이다.
    bool fileRejected = false;
    // 거부한 파일 대신 기억한 이전 내용을 읽었다(fileRejected일 때만 참일 수 있다). 거짓이면 그
    // 파일의 항목이 없어 원문이 보인다(처음 읽기, 기억 없는 읽기). 화면 알림 문구가 고른다.
    bool usedPreviousContent = false;
};

// 번역 파일마다 마지막으로 받은 내용(파일 머리를 통과한 byte)이다(Docs/Design/Localization 8.3절
// "파일 감시와 재게시", LZ3e). ReadCultureCatalog에 넘기면 파일 거부(크기 초과·JSON5 문법·파일
// 머리) 때 그 경로의 이전 내용으로 항목을 읽는다 — 번역자가 저장 중 실수해도 화면이 원문으로
// 바뀌지 않게. 경로는 읽기가 만든 그대로(`<루트>/<폴더>/<파일>`)로 비교한다. 지운 파일의 기억도
// 남는다. 데이터는 문구 allocator에 둔다.
//
// 스레드: 한 기억을 두 읽기가 동시에 쓰지 않는다(TextService는 게임 스레드에서만 쓴다).
//
// 사용 예:
//   TextCatalogFileMemory memory;
//   auto first = ReadCultureCatalog(files, roots, ko, TextCatalogReadMode::Preview, &memory);
//   // 번역자가 파일을 깨뜨려 저장해도 다음 읽기는 이전 항목을 보이고 Error 진단을 낸다.
//   auto again = ReadCultureCatalog(files, roots, ko, TextCatalogReadMode::Preview, &memory);
class ROCKS_TEXTCATALOG_API TextCatalogFileMemory final {
public:
    TextCatalogFileMemory() noexcept;
    ~TextCatalogFileMemory() noexcept;
    TextCatalogFileMemory(const TextCatalogFileMemory&) = delete;
    TextCatalogFileMemory& operator=(const TextCatalogFileMemory&) = delete;

    // 기억한 파일 수다.
    usize Size() const noexcept {
        return paths_.Size();
    }

    // path의 내용을 기억하는지다.
    bool Contains(StringView path) const noexcept;

    // path의 기억한 내용이다. 없으면 nullptr이고, 다음 Remember까지 유효하다.
    const Array<uint8>* Find(StringView path) const noexcept;

    // path의 내용을 bytes로 바꾼다(없으면 더한다). 오류: 할당 실패(그때 이전 기억은 그대로다).
    Result<void> Remember(StringView path, Span<const uint8> bytes) noexcept;

private:
    Array<String> paths_;
    // paths_와 같은 순서의 내용이다(UniquePtr라 배열이 자라도 내용은 옮겨지지 않는다).
    Array<UniquePtr<Array<uint8>>> contents_;
};

// 읽기 결과다. catalog의 culture는 언어 폴더 태그, revision은 이 프로세스에서 읽을 때마다 새
// 값이다. 진단 순서: 원문 파일 읽기(루트 순, 루트 안은 이름 순) → 언어 파일 읽기(같은 순) → 키
// 판정(원문에 없는 키·언어 파일 사이 중복·확정 전 — 언어 항목을 읽은 순). 루트마다 언어 폴더
// 다음에 그 Meta 하위 폴더, 그다음 Assets 하위 폴더를 읽는다.
struct TextCatalogReadResult {
    TextCatalogReadResult() noexcept : diagnostics(TextAllocator()) {
    }

    CatalogSnapshot catalog;
    Array<TextCatalogDiagnostic> diagnostics;
    // MaxTextCatalogDiagnostics를 넘어 담지 못한 진단 수다.
    usize omittedDiagnostics = 0;
    // 거부(Error 진단)의 수다(담지 못한 것 포함).
    usize errorCount = 0;
};

// roots(Localization 폴더 목록 — `<루트>/Content/Localization`, 엔진·프로젝트·플러그인 순으로
// 앞이 먼저)에서 culture 언어 폴더의 catalog를 읽는다. 모든 루트의 `<루트>/en/*.json5`(원문
// 언어 파일), `<루트>/en/Meta/*.json5`(메타데이터 원문 — TextCatalogMetadataFolder),
// `<루트>/en/Assets/*.json5`(에셋 문구 원문 — TextCatalogAssetsFolder)를 먼저 읽어 키로 합치고,
// 모든 루트의 `<루트>/<culture>/*.json5`(언어 파일)와 그 Meta·Assets 하위 폴더를 읽는다(폴더 안은
// 이름 순, 다른 하위 폴더는 읽지 않는다). 폴더가 없는 루트는 그 몫이 빈 것이다. 언어 폴더 바로
// 아래의 키는 코드 문구 키이고(TextId = CodeKeyTextId(키)) Meta·Assets의 키는 TextId 표준형
// (TryParseMetadataTextKey — TextId는 읽은 값)이다. 범위가 틀린 키(언어 폴더 바로 아래의 표준형,
// Meta·Assets 안의 표준형이 아닌 키)는 그 항목을 거부한다. 메타데이터 원문 항목은 source·context만
// 갖고 번역은 글자 그대로 검사한다(서식 아님 — 7.2절 "LZ5a2b 구현 규칙"). 에셋 원문 항목은
// source·args·asset·field만 갖고 원문·번역은 서식이다(7.2절 "LZ5c3b1 구현 규칙" — Assets 파일
// 이름은 TextCatalogAssetsRootStem이거나 논리 경로 구성 요소). 세 범위는 한 표라 같은 키는 루트
// 사이 합치기 규칙을 따른다. 파일의 culture 필드는 바깥 언어 폴더 태그와 정규화해 같아야 한다.
// scope(TextCatalogReadScope)로 Meta·Assets를 빼거나 domain을 고르거나 낡은 번역이나 도구 모듈의
// 코드 문구를 뺄 수 있다(쿠킹 — 7.6절 "LZ5b2a 구현 규칙"·"LZ5b2b 구현 규칙").
//
// 파일·항목 거부는 실패가 아니라 진단이다(7.2절 — 파일 머리, JSON5 문법, 항목 필드, 원문에 없는
// 키, 언어 파일 사이 중복 키). 확정 항목의 revision은 translatedFrom의 revision이라 원문이
// 바뀌었으면 해석이 원문을 보인다(LD4).
//
// memory(없어도 된다)가 있으면 파일 머리를 통과한 파일의 byte를 기억하고, 파일 거부(크기 초과·
// JSON5 문법·파일 머리 — 진단 fileRejected) 때 그 경로를 기억하면 이전 내용으로 항목을 읽고
// Warning 진단 "the previous content of the file is used until it is fixed"를 더한다. 기억이 없으면
// 그 파일의 항목은 없다(원문이 보인다). 쿠킹·도구는 memory 없이 부른다.
//
// 오류:
// - culture가 비었거나 원문 언어 폴더(SourceCultureFolder)이거나 pseudo 언어(`en-XA`·`pseudo` —
//   번역 파일이 없다)면, 빈 루트가 있으면, scope.domains가 규칙을 어기면 InvalidArgument.
// - 같은 키가 원문 파일 둘에서 다른 원문이면 AlreadyExists(두 파일을 Error 로그에 남긴다).
// - 폴더 열거·파일 읽기 IO 오류(파일·폴더 없음은 오류가 아니다)는 그 오류다.
// - 항목 수가 MaxCatalogEntries를 넘거나 번역 byte 합이 MaxCatalogBytes를 넘으면
//   CapacityExceeded. 할당 실패는 OutOfMemory다(ScopedTextAllocatorOverride 아래에서만 — 기본
//   문구 allocator는 실패를 Fatal로 바꾼다).
// - 서로 다른 키의 TextId(128비트 파생 Guid)가 겹치면 CatalogSnapshot::Create의 AlreadyExists다
//   (사실상 일어나지 않는다).
// 데이터는 문구 allocator(TextAllocator)에 둔다. 다른 스레드의 읽기와 동시에 불러도 된다.
//
// 사용 예:
//   const StringView roots[] = {"Engine/Content/Localization", "Game/Content/Localization"};
//   auto ko = CultureTag::Parse("ko");
//   auto read = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
//                                  ko.Value(), TextCatalogReadMode::Preview);
//   if (read) { store.Publish(read.Value().catalog); }
ROCKS_TEXTCATALOG_API Result<TextCatalogReadResult>
ReadCultureCatalog(platform::FileSystem& files, Span<const StringView> roots,
                   const CultureTag& culture, TextCatalogReadMode mode,
                   TextCatalogFileMemory* memory = nullptr,
                   const TextCatalogReadScope& scope = {}) noexcept;

// 원문 언어 파일을 합친 결과다(ReadSourceTexts). 진단 필드는 TextCatalogReadResult와 같은 뜻이다.
struct TextSourceReadResult {
    TextSourceReadResult() noexcept
        : texts(TextAllocator()), diagnostics(TextAllocator()), storage(TextAllocator()) {
    }

    // 합친 코드 문구 원문이다(키 byte 순, 키마다 하나 — 필드 검사에서 거부한 원문 항목은 없다).
    // 뷰는 storage를 가리키므로 결과를 옮겨도 결과가 사는 동안 유효하다. SetCodeTextRegistry에
    // 그대로 넘긴다.
    Array<CodeTextSource> texts;
    Array<TextCatalogDiagnostic> diagnostics;
    usize omittedDiagnostics = 0;
    usize errorCount = 0;
    // 읽은 원문 언어 파일 수다(거부한 파일 포함). 0이면 원문 언어 데이터가 없는 것이다(등록부를
    // 채우지 않는다 — 저장된 CodeLiteral의 못 찾음이 Warning으로 남게).
    usize sourceFiles = 0;
    // texts가 가리키는 키·원문 byte다. 바꾸거나 비우면 texts의 뷰가 무효가 되므로 손대지 않는다.
    Array<char> storage;
};

// roots(ReadCultureCatalog와 같은 Localization 폴더 목록)의 원문 언어 파일(`<루트>/en/*.json5` —
// 하위 폴더는 읽지 않는다)을 ReadCultureCatalog의 원문 단계와 같은 규칙으로 읽어 키로 합친다
// (Docs/Design/Localization 7.3절 "코드 문구 등록부 채우기", LZ3h4). 같은 키는 원문·args·maxChars가
// 같으면 하나다. 파일·항목 거부는 진단이다. 코드 문구 등록부에 들어갈 수 없는 원문 항목(키 문법
// IsValidTextKey 위반, 빈 원문, NUL, MaxTextLiteralBytes 초과, 잘못된 UTF-8)도 Error 진단 "text
// '<키>' cannot be a code text: …" 뒤 뺀다(그 항목 하나 때문에 SetCodeTextRegistry가 전체를
// 거부하지 않게). memory는 ReadCultureCatalog와 같다(깨진 파일은 이전 내용으로 읽는다).
//
// scope는 domains와 toolTexts만 본다(Meta·Assets는 원래 읽지 않고 currentOnly는 뜻이 없다).
//
// 오류: 빈 루트·scope.domains 규칙 위반 InvalidArgument, 같은 키의 다른 원문·args·maxChars
// AlreadyExists(두 자리를 Error 로그에 남긴다), 폴더 열거·파일 읽기 IO 오류(폴더·파일 없음은 오류가
// 아니다), 할당 실패(기본 문구 allocator면 Fatal). 실패하면 그때까지의 진단은 돌려주지
// 않는다(ReadCultureCatalog와 같다). 데이터는 문구 allocator에 둔다. 다른 스레드의 읽기와 동시에
// 불러도 된다.
//
// 사용 예:
//   auto read = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots));
//   if (read) { (void)SetCodeTextRegistry(read.Value().texts.View()); }
ROCKS_TEXTCATALOG_API Result<TextSourceReadResult>
ReadSourceTexts(platform::FileSystem& files, Span<const StringView> roots,
                TextCatalogFileMemory* memory = nullptr,
                const TextCatalogReadScope& scope = {}) noexcept;

} // namespace rocks
