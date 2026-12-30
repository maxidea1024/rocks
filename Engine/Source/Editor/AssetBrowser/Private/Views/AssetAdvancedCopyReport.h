#pragma once

#include "../Actions/AssetBrowserAdvancedCopyReview.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CheckBox;
class EditableTextBox;
class HeaderRow;
class TextLabel;
class TextShaper;
class TreeView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetAdvancedCopyTreeSource;

// 보고 트리의 열 번호다(머리 줄 AddColumn 순서).
inline constexpr usize AssetAdvancedCopyAssetColumn = 0;
inline constexpr usize AssetAdvancedCopySourceColumn = 1;
inline constexpr usize AssetAdvancedCopyDestinationColumn = 2;
inline constexpr usize AssetAdvancedCopyColumnCount = 3;

// Advanced Copy 보고 대화상자의 내용이다(Docs/Design/RocksStrata 36장 36.3절 23 — UE
// SAdvancedCopyReportDialog): 머리 글(대상 폴더 — 행이 없으면 "not selected any valid sources"),
// 열 머리(Asset·Source·Relative Destination, 같은 비율)와 계획 트리(처음엔 접힘, 행 고르기 하나),
// "Generate Dependencies to Copy" 고르기 칸, Find·Replace 글 상자다. 고르기 칸은 계획 행 고름을
// 바꾸고(Shift면 자손까지), Generate Dependencies를 바꾸면 계획을 다시 만들어 트리를 새로 채우며,
// Find·Replace가 바뀌면 Relative Destination 열을 바로 다시 푼다. 켠 행 유무가 바뀌면 알린다(OK
// 단추).
//
// 사용 예(prompter):
//   auto report = SharedPtr<AssetAdvancedCopyReport>::TryMake(allocator, allocator, shaper);
//   (void)report.Value()->Initialize(review);
//   report.Value()->SetOnCheckedChanged(...);   // dialog->SetButtonEnabled(0, hasChecked)
//   // CustomDialog content = report — 답할 때 FindText()·ReplaceText()를 읽는다.
//
// 수명: review의 계획·색인·입력은 이 객체보다 오래 산다(동작이 답까지 쥔다). 셰이퍼는 공유한다.
// UI 스레드 전용이다.
class AssetAdvancedCopyReport final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetAdvancedCopyReport, ui::Element)

public:
    AssetAdvancedCopyReport(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetAdvancedCopyReport() noexcept override;

    // 부품을 만들고 계획을 보인다. 오류: review 계획·색인이 없음 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당·셰이핑 실패.
    Result<void> Initialize(const AssetBrowserAdvancedCopyReview& review) noexcept;
    // 켠 행이 있는지가 바뀔 수 있을 때 부른다(인자는 지금 값 — OK 단추).
    void SetOnCheckedChanged(Delegate<void(bool)>&& callback) noexcept;

    const AssetAdvancedCopyPlan& Plan() const noexcept {
        return *review_.plan;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // Find·Replace 상자의 지금 글이다.
    StringView FindText() const noexcept;
    StringView ReplaceText() const noexcept;
    // row의 Relative Destination 열 글이다(Find/Replace를 적용한 상대 대상의 디렉터리). 오류: 범위
    // 밖 InvalidArgument, 할당 실패.
    Result<void> DestinationShown(uint32 row, String& out) const noexcept;
    // 고르기 칸 누름이다: row를 checked로(user가 Shift를 누른 채면 자손 행도 — UE
    // ApplyWillCopyCheckedState). user는 칸을 누른 사용자다(CheckBox::ActivatingUser).
    void ToggleRow(uint32 row, bool checked, uint32 user) noexcept;
    // row 고름을 바꾼다(recursive면 자손까지 — 시험·self-check가 Shift 없이 부른다).
    void SetRowChecked(uint32 row, bool checked, bool recursive) noexcept;
    // Generate Dependencies를 바꾸고 계획을 다시 만든다(고름은 처음 규칙으로 — 칸도 같은 값).
    // 오류는 AssetAdvancedCopyPlan::Build와 같다(실패하면 행이 없다 — Warning).
    Result<void> SetGenerateDependencies(bool generate) noexcept;
    // Find·Replace 상자 글을 바꾼다(사람이 친 것과 같다 — 열을 다시 푼다).
    Result<void> SetFindReplace(StringView find, StringView replace) noexcept;

    // 부품이다(시험·self-check). Initialize 전이면 nullptr이다.
    ui::HeaderRow* Header() const noexcept;
    ui::TreeView* Tree() const noexcept;
    ui::CheckBox* Dependencies() const noexcept;
    ui::TextLabel* Message() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildMessage() noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildTree() noexcept;
    Result<void> BuildOptions() noexcept;
    // 머리 글을 계획에 맞춘다(행이 없으면 다른 글).
    Result<void> UpdateMessage() noexcept;
    // 보이는 행의 Relative Destination 글을 다시 푼다.
    void RefreshDestinations() noexcept;
    void NotifyChecked() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetBrowserAdvancedCopyReview review_{};
    SharedPtr<AssetAdvancedCopyTreeSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextLabel> message_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::CheckBox> dependencies_;
    SharedPtr<ui::EditableTextBox> find_;
    SharedPtr<ui::EditableTextBox> replace_;
    Delegate<void(bool)> onCheckedChanged_;
    bool initialized_ = false;
};

} // namespace rocks::editor
