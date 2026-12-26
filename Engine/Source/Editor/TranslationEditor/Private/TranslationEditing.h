#pragma once

#include "TranslationSaveSummary.h"
#include "TranslationSortOrder.h"
#include "TranslationTab.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <LocalizationTools/TranslationWorkspace.h>
#include <Platform/File.h>
#include <ToolElements/Filtering/TextFilterExpression.h>

namespace rocks::editor {

// 번역 패널의 화면 없는 편집 상태다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 연 언어의
// 작업 모델, 저장하지 않은 글(초안), 목록의 거르기와 정렬, 고른 행을 가진다. 모듈이 쥐어 패널을
// 닫았다 열어도 남는다.
//
// 행 번호는 작업 모델의 행 번호다(TranslationWorkspace::Rows). 언어를 열거나 다시 읽거나 저장하면
// 바뀔 수 있으므로 그 뒤에는 Shown과 SelectedRow를 다시 읽는다. 행 번호를 받는 함수에 범위 밖
// 번호를 넘기면 Fatal이다. UI 스레드 전용이다. 파일을 읽고 쓰는 함수는 끝날 때까지 막는다.
//
// 사용 예:
//   TranslationEditing editing(allocator, platform::PhysicalFileSystem());
//   if (auto started = editing.Start(engineDirectory, projectDirectory, "ko"); !started) { … }
//   (void)editing.SetTab(TranslationTab::Untranslated);
//   (void)editing.Select(editing.Shown()[0]);
//   (void)editing.SetDraft(editing.SelectedRow(), "열기");
//   auto saved = editing.Save(editing.SelectedRow(), TranslationReview::Translated);
class TranslationEditing final {
public:
    TranslationEditing(Allocator& allocator, platform::FileSystem& files) noexcept;

    TranslationEditing(const TranslationEditing&) = delete;
    TranslationEditing& operator=(const TranslationEditing&) = delete;

    // 디렉터리를 정하고 언어 하나를 연다. 이미 연 언어가 아직 있으면 그 언어를 다시 읽고, 아니면
    // preferredCulture로 볼 때 먼저 찾는 언어(ko-KR이면 ko), 없으면 목록의 첫 언어를 연다. 언어가
    // 하나도 없으면 열지 않고 성공이다(Workspace().Cultures()가 빈다). 오류는
    // TranslationWorkspace의 SetDirectories·RefreshCultures·Open과 같다.
    Result<void> Start(StringView engineDirectory, StringView projectDirectory,
                       StringView preferredCulture) noexcept;

    // culture를 연다. 초안은 언어마다 남는다. 같은 키가 목록에 있으면 고름도 남는다. 오류는
    // TranslationWorkspace::Open과 같고, 실패하면 앞 언어가 그대로다.
    Result<void> OpenCulture(const CultureTag& culture) noexcept;

    // 연 언어를 디스크에서 다시 읽는다. 초안은 남는다(원문이 사라진 키의 초안은 로그에 적고
    // 지운다). 오류는 TranslationWorkspace::Reload와 같다.
    Result<void> Reload() noexcept;

    const TranslationWorkspace& Workspace() const noexcept {
        return workspace_;
    }

    // 거르기와 무관한 그 탭의 행 수다.
    usize TabCount(TranslationTab tab) const noexcept;
    // 번역이 끝난(Completed) 행의 백분율이다(내림, 행이 없으면 100).
    uint32 CompletedPercent() const noexcept;

    TranslationTab Tab() const noexcept {
        return tab_;
    }

    // 목록의 영역이다(빈 값이면 모두).
    StringView Area() const noexcept {
        return area_.View();
    }

    const TranslationSortOrder& SortOrder() const noexcept {
        return order_;
    }

    // 거르기를 바꾼다. 고른 행이 맞지 않으면 고름을 푼다. 오류: 할당 실패.
    Result<void> SetTab(TranslationTab tab) noexcept;
    // 모르는 영역이면 모두를 보인다.
    Result<void> SetArea(StringView area) noexcept;
    // 찾기 식이다(TextFilterExpression — 키·원문·번역·메모에서 찾고 Key·Source·Translation·Note·
    // Area·State로 비교한다). 해석할 수 없으면 InvalidArgument이고 앞 식과 목록이 그대로다.
    Result<void> SetSearch(StringView text) noexcept;
    // 지금 쓰는 찾기 식이다.
    StringView Search() const noexcept {
        return search_.View();
    }

    Result<void> SetSortOrder(TranslationSortOrder order) noexcept;
    // 화면 언어가 바뀐 뒤 다시 정렬한다.
    Result<void> RefreshOrder() noexcept;

    // 목록에 보일 행이다(보이는 순서). 저장해서 거르기에 맞지 않게 된 행은 고름이 옮겨질 때까지
    // 남는다.
    Span<const usize> Shown() const noexcept {
        return shown_.View();
    }

    // 행을 고른다(IndexNone이면 푼다). 오류: 할당 실패.
    Result<void> Select(usize row) noexcept;
    // keys(원문 키나 TextId 표준형)의 행을 보이고 첫 행을 고른다(화면에서 고른 문구). culture로 볼
    // 때 먼저 찾는 언어가 목록에 있으면 그 언어를 먼저 연다. 하나도 찾지 못하면 한 번 다시 읽는다.
    // 하나면 지금 목록에 없을 때만 거르기를 풀고, 둘 이상이면 찾기 식을 그 키들로 바꾼다. 찾은
    // 수를 돌려준다. 0이면 거르기와 고름이 그대로다. 오류: OpenCulture·Reload의 오류, 할당 실패.
    Result<usize> Reveal(Span<const StringView> keys, StringView culture) noexcept;
    // 고른 행이다(없으면 IndexNone).
    usize SelectedRow() const noexcept;
    // 목록에서 고른 행 다음 행이다(없으면 IndexNone).
    usize NextShown() const noexcept;

    // 저장된 번역이다(없으면 빈 값). 수명은 작업 모델의 Rows와 같다.
    StringView SavedText(usize row) const noexcept;
    // 초안이 있으면 초안, 없으면 저장된 번역이다. 그 초안이 바뀔 때까지 유효하다.
    StringView EditedText(usize row) const noexcept;
    bool HasDraft(usize row) const noexcept;
    // 이 행을 저장할 수 있는지다(막힌 행이나 언어 폴더가 없는 행이면 거짓).
    bool IsWritable(usize row) const noexcept;

    // 고친 글을 초안으로 둔다. 저장된 번역과 같으면 초안을 지운다. 목록은 그대로다(치는 동안 줄이
    // 움직이지 않는다). text는 EditedText의 뷰여도 된다. 오류: 저장할 수 없는 행 PermissionDenied,
    // 할당 실패.
    Result<void> SetDraft(usize row, StringView text) noexcept;
    void RevertDraft(usize row) noexcept;

    // 연 언어의 초안 수와 모든 언어의 초안 수다.
    usize OpenDraftCount() const noexcept;
    usize DraftCount() const noexcept {
        return drafts_.Size();
    }

    // 지금 글을 검사한다. 결과는 Workspace()의 Findings·ErrorCount다. 오류는
    // TranslationWorkspace::Check와 같다.
    Result<void> Check(usize row) noexcept;

    // 지금 글을 확정해 쓴다. Written과 Unchanged면 초안을 지운다. Changed면 다시 읽고 초안을
    // 남긴다. 그 밖의 결과와 오류는 TranslationWorkspace::Save와 같고 초안이 남는다.
    Result<TranslationWriteResult> Save(usize row, TranslationReview review) noexcept;
    // 저장된 번역과 초안을 지운다. 결과와 오류는 TranslationWorkspace::Clear와 같다.
    Result<TranslationWriteResult> Clear(usize row) noexcept;

    // 연 언어의 초안을 키 순으로 모두 저장한다. 쓰지 못한 것은 남기고 처음 것을 고른다. 거르기에
    // 맞지 않아도 그 행은 목록에 보인다. 오류: 할당 실패.
    Result<TranslationSaveSummary> SaveDrafts() noexcept;
    // 모든 언어의 초안을 저장한다. 쓰지 못한 것이 있으면 그 언어를 연 채 멈추고, 다 썼으면 처음
    // 언어로 돌아온다. 오류: 할당 실패, 언어를 열지 못함.
    Result<TranslationSaveSummary> SaveAllDrafts() noexcept;

private:
    // 저장하지 않은 글이다.
    struct Draft {
        explicit Draft(Allocator& allocator) noexcept : key(allocator), text(allocator) {
        }

        CultureTag culture;
        String key;
        String text;
    };

    // 필터 식이 묻는 행이다.
    class RowTarget;

    // culture로 볼 때 먼저 찾는 언어의 번호다(목록에 없으면 IndexNone).
    usize FindShownCulture(StringView culture) const noexcept;
    // keys의 행이다(차례대로, 겹친 것은 한 번).
    Result<void> FindRows(Span<const StringView> keys, Array<usize>& rows) const noexcept;
    void RequireRow(usize row) const noexcept;
    StringView KeyOf(usize row) const noexcept;
    // 연 언어의 key 초안이다(없으면 IndexNone).
    usize FindDraft(StringView key) const noexcept;
    void RemoveDraft(StringView key) noexcept;
    // 읽은 뒤의 정리다: 사라진 키와 저장된 글과 같아진 초안, 없어진 영역을 지우고 목록을 다시
    // 만든다.
    Result<void> AfterRead() noexcept;
    bool Matches(usize row) const noexcept;
    // 거르기를 바꾼 뒤다: 맞지 않는 고름을 풀고 목록을 다시 만든다.
    Result<void> Refilter() noexcept;
    Result<void> UpdateShown() noexcept;
    // 저장하고 초안을 정리한다. 목록은 다시 만들지 않는다.
    Result<TranslationWriteResult> SaveRow(usize row, TranslationReview review) noexcept;
    // 쓰기의 결과를 초안에 반영한다. key는 작업 모델 밖의 글이다.
    Result<TranslationWriteResult> AfterWrite(StringView key,
                                              Result<TranslationWriteResult>&& written) noexcept;

    Allocator& allocator_;
    TranslationWorkspace workspace_;
    Array<Draft> drafts_;
    TranslationTab tab_ = TranslationTab::All;
    String area_;
    String search_;
    ui::TextFilterExpression filter_;
    TranslationSortOrder order_;
    Array<usize> shown_;
    String selected_;
    // 고른 행이 거르기에 맞지 않아도 목록에 남긴다(저장했거나 다시 읽은 뒤).
    bool pinned_ = false;
};

} // namespace rocks::editor
