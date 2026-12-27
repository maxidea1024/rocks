#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <LocalizationTools/TextSourceState.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogInspection.h>
#include <TextCatalog/TranslatedTextCheck.h>

namespace rocks {

// 원문 하나의 행이다. 행 번호는 TextCatalogInspection::sources 색인과 같다(키 byte 순).
struct TranslationRow {
    // 보이고 고칠 언어 항목(TextCatalogInspection::entries 색인)이다: 번역문이 있는 첫 항목, 그런
    // 항목이 없으면 그 원문의 첫 항목, 항목이 하나도 없으면 IndexNone이다.
    usize entry = IndexNone;
    TextSourceState state = TextSourceState::New;
    // 참이면 이 행은 쓸 수 없다(Save·Clear가 Blocked를 돌려준다): 언어 항목이 필드 검사에서
    // 거부됐거나 언어 파일 둘에 있거나, 항목이 없는데 같은 범위의 언어 파일이 통째로 거부됐다. 그
    // 파일을 손으로 고쳐야 한다(까닭은 Inspection().diagnostics).
    bool blocked = false;
    // 참이면 이 행을 쓸 파일의 언어 폴더가 없다(Save가 NoCultureFolder를 돌려준다).
    bool noCultureFolder = false;
    // 영역(TranslationWorkspace::Areas 색인)이다.
    usize area = 0;
};

// 저장할 때 적는 확정 상태다(번역 파일의 state).
enum class TranslationReview : uint8 {
    Translated, // 번역함(`translated`)
    Reviewed    // 검수까지 끝남(`reviewed` — 원문 복사·문자 체계 경고를 내지 않는다)
};

// Save·Clear의 결과다. Written이 아니면 파일은 그대로다.
enum class TranslationWriteResult : uint8 {
    Written,         // 썼고 그 언어를 다시 읽었다(행 번호가 바뀔 수 있다 — Find로 다시 찾는다)
    Unchanged,       // 이미 그 상태다
    Refused,         // 항목 검사 오류가 있다(Findings())
    Blocked,         // TranslationRow::blocked — 파일을 손으로 고쳐야 한다
    NoCultureFolder, // 그 원문의 루트에 언어 폴더가 없다(Problem()이 폴더를 알린다)
    Changed,         // 읽은 뒤 그 항목이나 파일이 바뀌었다(Reload 뒤 다시 저장한다)
    Unwritable       // 파일에 다시 쓸 수 없는 값(NaN·Infinity·너무 깊은 중첩)이 있다
};

// 번역 패널의 화면 없는 작업 모델이다(Docs/Design/Localization 7.10절 "LZ18a 구현 규칙"). 언어
// 하나의 번역 파일을 읽어 원문마다 행을 보이고, 고친 번역문을 검사해 번역 파일(JSON5 정본)에 바로
// 확정해 쓴다. 상태 분류는 text-status, 검사는 7.9절 항목 검사, 쓰는 모양은 text-import와 같다.
//
// 저장한 번역의 실행 취소는 없다(파일 변경이라 소스 관리가 되돌린다). TextService를 모른다 — 실행
// 중인 화면은 파일 감시(7.8절)가 바꾼다. 만든 스레드에서만 쓴다. 파일을 읽고 쓰는 함수는 끝날
// 때까지 막는다.
//
// 사용 예:
//   TranslationWorkspace workspace;
//   if (auto set = workspace.SetDirectories(engineDirectory, projectDirectory); !set) { … }
//   if (auto found = workspace.RefreshCultures(); !found) { /* workspace.Problem() */ }
//   if (auto opened = workspace.Open(workspace.Cultures()[0]); !opened) { … }
//   const usize row = workspace.Find("File.Open");
//   auto saved = workspace.Save(row, "열기", TranslationReview::Translated);
//   if (saved && saved.Value() == TranslationWriteResult::Refused) {
//       for (const TranslatedTextFinding& finding : workspace.Findings()) { … }
//   }
class ROCKS_LOCALIZATIONTOOLS_API TranslationWorkspace {
public:
    // 디스크(platform::PhysicalFileSystem)를 읽고 쓴다.
    TranslationWorkspace() noexcept;
    // files로 읽고 쓴다(시험이 파일 시스템을 바꿔 끼운다). files는 이 객체보다 오래 산다.
    explicit TranslationWorkspace(platform::FileSystem& files) noexcept;
    TranslationWorkspace(const TranslationWorkspace&) = delete;
    TranslationWorkspace& operator=(const TranslationWorkspace&) = delete;

    // 엔진 디렉터리(Content·Plugins의 부모)와 프로젝트 디렉터리(비면 엔진만)를 정한다(경로는
    // 복사한다). 읽은 내용은 그대로다 — 다음 RefreshCultures·Open·Reload부터 쓴다. 오류: 빈
    // engineDirectory InvalidArgument, 할당 실패.
    Result<void> SetDirectories(StringView engineDirectory, StringView projectDirectory) noexcept;

    // 루트(엔진, 엔진 플러그인, 프로젝트, 프로젝트 플러그인)를 다시 찾아 언어 목록만 새로 만든다.
    // 연 언어의 내용은 그대로다. 오류: SetDirectories를 부르지 않았으면 NotReady, 루트를 다 찾지
    // 못했으면(너무 깊은 폴더) CorruptData, IO·할당 실패. 까닭은 Problem()이고
    // 실패하면 앞 목록을 그대로 둔다.
    Result<void> RefreshCultures() noexcept;

    // 모든 루트의 언어 폴더 합집합이다(태그 byte 순, 원문 언어·pseudo 언어·정규화한 태그가 아닌
    // 이름 제외). 언어를 더하는 함수는 없다(번역 정책의 결정이다). 다음 읽기까지 유효하다.
    Span<const CultureTag> Cultures() const noexcept;

    // culture를 읽어 행을 만든다(루트와 언어 목록도 다시 찾는다). 언어 폴더가 하나도 없어도 열린다
    // (모든 행이 New이고 저장은 NoCultureFolder다). 오류: RefreshCultures의 오류, 원문 언어·pseudo
    // 언어·빈 태그 InvalidArgument, 원문 파일끼리 같은 키의 원문이 다르면
    // AlreadyExists(text-check가 자리를 보인다). 실패하면 앞서 읽은 내용을 그대로 둔다.
    Result<void> Open(const CultureTag& culture) noexcept;

    // 연 언어를 디스크에서 다시 읽는다. 연 언어가 없으면 NotReady, 그 밖의 오류는 Open과 같다.
    Result<void> Reload() noexcept;

    // 연 언어를 닫는다: Culture()·Rows()·Areas()·Findings()가 빈다. 언어 목록과 Problem()은
    // 그대로이고 파일은 건드리지 않는다. 연 언어가 없어도 된다.
    void Close() noexcept;

    // 연 언어다(없으면 빈 태그).
    const CultureTag& Culture() const noexcept;

    // 원문마다의 행이다. 다음 읽기(Open·Reload·Written인 Save·Clear)까지 유효하다.
    Span<const TranslationRow> Rows() const noexcept;

    // 행이 있는 영역의 이름이다(byte 순, 겹치지 않는다). text-status의 영역과 같다: 코드 문구는
    // 키의 첫 segment, 메타데이터는 `Meta.<모듈>`, 에셋은 `Assets.<폴더>`다. 수명은 Rows()와 같다.
    Span<const String> Areas() const noexcept;

    // 읽은 원문·언어 항목·진단이다(행 번호 = sources 색인). 수명은 Rows()와 같다.
    const TextCatalogInspection& Inspection() const noexcept;

    // 그 상태인 행의 수다. 열거 밖 값은 계약 위반(Fatal)이다.
    usize Count(TextSourceState state) const noexcept;

    // 키(메타데이터·에셋 문구는 TextId 표준형)의 행이다. 없으면 IndexNone이다. 다시 읽으면 행
    // 번호가 바뀔 수 있으므로 화면은 키를 쥐고 다시 찾는다.
    usize Find(StringView key) const noexcept;

    // text를 그 행의 지금 원문과 대조한다(결과는 Findings()·ErrorCount()). 파일을 읽지 않아
    // 글자마다 불러도 된다. 전제: row < Rows().Size()(어기면 Fatal). 오류:
    // TranslatedTextChecker::Check와 같다.
    Result<void> Check(usize row, StringView text, TranslationReview review) noexcept;

    // 마지막 Check나 Save가 찾은 것이다(규칙 순 — message는 주어 없는 영어 술부). 다음 Check·Save·
    // Open·Reload·Clear까지 유효하다.
    Span<const TranslatedTextFinding> Findings() const noexcept;

    // 마지막 Check나 Save가 찾은 것 중 Error 수다.
    usize ErrorCount() const noexcept;

    // 번역문을 확정해 쓴다: text, translatedFrom(지금 원문), state(review), accepted(글의 해시).
    // 다른 필드와 항목은 그대로다. 언어 항목이 있으면 그 파일에, 없으면 원문 파일과 같은
    // 루트·이름의 언어 파일에 쓴다(파일이 없으면 만든다 — 언어 폴더는 만들지 않는다). text는
    // Inspection()이 가리키는 글이어도 된다. 판정 차례: Blocked → Refused → Unchanged →
    // NoCultureFolder → Changed → Unwritable → Written.
    //
    // 썼지만 폴더 갱신이 디스크에 남았는지 확인하지 못했으면 Written이고 Problem()이 비어 있지
    // 않다. 전제: row < Rows().Size()(어기면 Fatal). 오류: IO·할당 실패(파일은 앞 것 그대로), 쓴 뒤
    // 다시 읽기 실패(파일은 새 것이고 행은 앞 것이다 — 까닭은 Problem(), Reload로 다시 읽는다).
    Result<TranslationWriteResult> Save(usize row, StringView text,
                                        TranslationReview review) noexcept;

    // 그 행의 번역을 지운다(state를 new로 — text·translatedFrom·accepted를 뺀다. text-import
    // --allow-clear와 같다). 번역문이 없으면 Unchanged다. 전제와 오류는 Save와 같다.
    Result<TranslationWriteResult> Clear(usize row) noexcept;

    // 마지막으로 실패한 까닭이나 알릴 것이다(영어, 여러 줄일 수 있다 — 없으면 빈 값). 다음 읽기·
    // 쓰기까지 유효하다.
    StringView Problem() const noexcept;

    // 화면에 보일 짧은 경로다: path가 엔진이나 프로젝트 디렉터리의 부모 아래면 그 부모를 뗀 뒷부분,
    // 아니면 path 그대로다(byte로 견준다 — Inspection().files의 경로는 SetDirectories에 준 표기로
    // 시작한다). 파일을 열 때는 원래 경로를 쓴다. path를 빌린다.
    //   "C:/work/rocks/Engine/Content/Localization/en/Alpha.json5"
    //     → "Engine/Content/Localization/en/Alpha.json5"
    StringView ShortPath(StringView path) const noexcept;

private:
    // 한 번 읽은 내용이다(다 읽은 뒤 통째로 바꿔 넣는다).
    struct Contents {
        Contents() noexcept;

        // 찾은 Localization 폴더, 그 뷰, 폴더마다 연 언어의 폴더가 있는지다.
        Array<String> folders;
        Array<StringView> folderViews;
        Array<bool> cultureFolders;
        CultureTag culture;
        TextCatalogInspection inspection;
        Array<TranslationRow> rows;
        Array<String> areas;
        usize counts[TextSourceStateCount] = {};
    };

    Result<void> FindRoots(Array<String>& folders, Array<CultureTag>& cultures) noexcept;
    Result<void> Load(const CultureTag& culture) noexcept;
    Result<void> ReadContents(Contents& contents) noexcept;
    Result<void> MakeRows(Contents& contents) noexcept;
    static Result<void> FindMissingFolders(Contents& contents) noexcept;
    static Result<void> MakeAreas(Contents& contents) noexcept;
    const TranslationRow& RowAt(usize row) const noexcept;
    Result<TranslationWriteResult> Write(usize row, StringView text, StringView state,
                                         bool clear) noexcept;
    // 실패한 까닭을 `<path>: <message>`로 적는다.
    void Describe(StringView path, StringView message) noexcept;
    Result<TranslationWriteResult> FailedAt(StringView path, ErrorCode error) noexcept;

    platform::FileSystem& files_;
    String engineDirectory_;
    String projectDirectory_;
    Array<CultureTag> cultures_;
    Contents contents_;
    TranslatedTextChecker checker_;
    // 마지막 읽기·쓰기 뒤에 Check나 Save가 있었는지다(없으면 checker_의 결과는 옛 행의 것이다).
    bool checked_ = false;
    String problem_;
};

} // namespace rocks
