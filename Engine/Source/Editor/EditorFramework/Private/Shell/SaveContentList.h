#pragma once

#include "SaveContentRow.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class CheckBox;
class HeaderRow;
class ListView;
class MenuAnchor;
class TextShaper;
class VerticalStack;
enum class CheckState : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class SaveContentListSource;

// 목록의 열 번호다(머리 줄 AddColumn 순서 — UE SPackagesDialog).
inline constexpr usize SaveContentCheckColumn = 0;
inline constexpr usize SaveContentStateColumn = 1;
inline constexpr usize SaveContentAssetColumn = 2;
inline constexpr usize SaveContentFileColumn = 3;
inline constexpr usize SaveContentTypeColumn = 4;

// Save Content 물음의 패키지 목록이다(Docs/Design/RocksStrata 33.10절 10 — UE SPackagesDialog의
// SListView). 머리 줄은 전체 고르기 칸, 상태 아이콘 자리, Asset, File, Type이고, 글 열의 머리를
// 누르면 정렬한다(처음은 Asset 오름차순). 행은 처음에 모두 켜져 있다. 목록에서 고른 행의 칸을
// 누르면 고른 행이 함께 바뀐다. 오른쪽 단추 메뉴는 고른 행의 파일 경로와 패키지 경로를 복사한다.
// 먼저 저장해야 하는 행은 이어져 있다(SetChosen).
//
// 행 번호는 rows의 번호다(정렬과 무관하다).
//
// 사용 예:
//   auto list = SharedPtr<SaveContentList>::TryMake(allocator, allocator, shaper, Move(rows));
//   (void)list.Value()->Initialize();
//   ... if (list.Value()->IsChosen(0)) { /* Row(0).id를 저장한다 */ }
//
// 수명: 행은 목록이 쥔다(닫힌 창은 다음 프레임까지 그려진다). UI 스레드 전용이다.
class SaveContentList final : public ui::Element {
    ROCKS_UI_ELEMENT(SaveContentList, ui::Element)

public:
    SaveContentList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    Array<SaveContentRow>&& rows) noexcept;
    ~SaveContentList() noexcept override;

    // 부품을 만든다. 오류: 두 번 부르면 AlreadyExists, 할당·셰이핑 실패.
    Result<void> Initialize() noexcept;

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    // index 행이다(index < RowCount()).
    const SaveContentRow& Row(usize index) const noexcept {
        return rows_[index];
    }

    // 정렬한 자리 at의 행 번호다(at < RowCount()).
    usize RowAt(usize at) const noexcept {
        return order_[at];
    }

    // 목록 항목 키와 행 번호다(키는 행 번호 + 1 — 정렬이 바뀌어도 고른 행이 따라간다).
    static constexpr uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static constexpr usize IndexOf(uint64 key) noexcept {
        return static_cast<usize>(key - 1);
    }

    bool IsChosen(usize index) const noexcept {
        return index < chosen_.Size() && chosen_[index];
    }

    // index 행을 켜거나 끈다. 켜면 먼저 저장해야 하는 행도 켜고, 끄면 그 행이 먼저 저장돼야 하는
    // 행도 끈다(사용자가 끈 것을 조용히 저장하지 않는다). 범위 밖은 무시한다.
    void SetChosen(usize index, bool chosen) noexcept;
    void SetAllChosen(bool chosen) noexcept;
    // 행 칸을 누른 것이다: 목록에서 고른 행이면 고른 행 모두, 아니면 그 행만 바꾼다.
    void ToggleRow(usize index, bool chosen) noexcept;
    // 머리 칸의 상태다(모두 켜짐, 모두 꺼짐, 섞임).
    ui::CheckState AllState() const noexcept;

    // column으로 정렬한다(머리 누름과 같다). 고르기 칸 열과 None은 무시한다.
    void SortBy(usize column, ui::ColumnSortMode mode) noexcept;

    // 목록에서 고른 행의 파일 경로나 패키지 경로를 보이는 차례로, 줄마다 하나씩 클립보드에 쓴다.
    void CopySelectedFiles() noexcept;
    void CopySelectedPaths() noexcept;
    bool HasSelectedFile() const noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 부품이다(행 배치·시험·self-test). Initialize 전이면 null이다.
    ui::HeaderRow* Header() const noexcept;
    ui::ListView* View() const noexcept;
    ui::CheckBox* AllCheck() const noexcept;
    ui::MenuAnchor* RowMenu() const noexcept;
    // 지금 보이는 index 행의 고르기 칸이다(화면 밖이거나 아직 배치 전이면 null).
    ui::CheckBox* RowCheck(usize index) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Result<void> BuildMessage(ui::VerticalStack& stack) noexcept;
    Result<void> BuildHeader(ui::VerticalStack& stack) noexcept;
    Result<void> BuildView(ui::VerticalStack& stack) noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;
    void CopySelected(String SaveContentRow::* field) noexcept;
    // left 행이 right 행보다 앞이면 음수다(sortColumn_ 열, 같으면 이름과 경로).
    int CompareRows(usize left, usize right) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<SaveContentRow> rows_;
    // 행마다 켜졌는지와 정렬에 쓰는 종류 이름이다(rows_ 번호).
    Array<bool> chosen_;
    Array<String> typeNames_;
    // 보이는 차례의 행 번호다.
    Array<usize> order_;
    usize sortColumn_ = SaveContentAssetColumn;
    ui::ColumnSortMode sortMode_ = ui::ColumnSortMode::Ascending;
    SharedPtr<SaveContentListSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> view_;
    SharedPtr<ui::CheckBox> allCheck_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
};

} // namespace rocks::editor
