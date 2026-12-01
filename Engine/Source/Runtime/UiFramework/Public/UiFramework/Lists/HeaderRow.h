#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/HeaderRowStyle.h>
#include <UiFramework/Lists/HeaderColumnArgs.h>
#include <UiFramework/Lists/HeaderColumnLayout.h>

namespace rocks::ui {

class HeaderColumnCell;
class Splitter;
class TextShaper;

// 목록 위 열 머리다(Docs/Design/UiToolkit 26.5절 — UE SHeaderRow). 열마다 머리 칸(글자·정렬 화살표)
// 을 두고 열 경계는 분할 막대(Fill 모드, 경계 두께 1)로 끈다 — 채움 열은 무게, 고정 열은 끌 수
// 없고, 수동 열은 폭을 끈다. 머리를 누르면 정렬 요청(없음 → 오름, 그 뒤 내림 ↔ 오름 — UE
// ApplySortMode) 이고 앱이 정렬한 뒤 SetSortMode로 상태를 돌려 둔다. 행은 ColumnLayout(머리 로컬
// x·폭)으로 같은 자리에 칸을 놓고, 폭·보이기가 바뀌면 열 바뀜 콜백을 받는다. 스타일 키
// "TableView.Header".
//
// 사용 예(Outliner):
//   auto header = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper);
//   (void)header.Value()->Initialize(13);
//   (void)header.Value()->AddColumn({.id = "Visible", .sizing = HeaderColumnSizing::Fixed,
//                                    .width = 24, .sortable = false, .hideable = false});
//   (void)header.Value()->AddColumn({.id = "Label", .label = "Item Label"});
class ROCKS_UIFRAMEWORK_API HeaderRow final : public Element {
    ROCKS_UI_ELEMENT(HeaderRow, Element)

public:
    // 정렬 요청이다(열 번호, 요청한 다음 상태).
    using SortRequest = Delegate<void(usize, ColumnSortMode)>;

    HeaderRow(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~HeaderRow() noexcept override;

    // 분할 막대를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument다.
    Result<void> Initialize(float fontSize) noexcept;
    // 열을 뒤에 더하고 그 번호다. id가 비었거나 겹치면 InvalidArgument, 폭·최소가 0 이상 유한수가
    // 아니면 InvalidArgument다.
    Result<usize> AddColumn(const HeaderColumnArgs& args) noexcept;
    usize ColumnCount() const noexcept;
    Optional<usize> FindColumn(StringView id) const noexcept;
    StringView ColumnId(usize column) const noexcept;
    Result<void> SetSortMode(usize column, ColumnSortMode mode) noexcept;
    ColumnSortMode GetSortMode(usize column) const noexcept;
    // 숨길 수 없는 열을 숨기면 InvalidArgument다.
    Result<void> SetColumnVisible(usize column, bool visible) noexcept;
    bool IsColumnVisible(usize column) const noexcept;
    bool IsColumnHideable(usize column) const noexcept;
    // 마지막 배치의 열 자리다(머리 로컬). 범위 밖은 보이지 않는 빈 값이다.
    HeaderColumnLayout ColumnLayout(usize column) const noexcept;

    void SetOnSort(SortRequest&& callback) noexcept;
    void SetOnColumnsChanged(Delegate<void()>&& callback) noexcept;
    // 머리 칸 누름과 같은 정렬 요청이다(시험·키보드).
    void RequestSort(usize column) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    struct Column {
        explicit Column(Allocator& allocator) noexcept : id(allocator), toolTip(allocator) {
        }

        String id;
        String toolTip;
        HeaderColumnSizing sizing = HeaderColumnSizing::Fill;
        float width = 1.0f;
        bool sortable = true;
        ColumnSortMode sortMode = ColumnSortMode::None;
        bool hideable = true;
        bool visible = true;
        SharedPtr<HeaderColumnCell> cell;
    };

    void ApplyStyles(const UiHostServices& host) noexcept override;
    void ApplyHeaderStyle() noexcept;
    void HandleResized(usize column, float value) noexcept;
    Result<SharedPtr<Element>> MakeColumnToolTip(usize column) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    HeaderRowStyle style_;
    SharedPtr<Splitter> splitter_;
    Array<Column> columns_;
    SortRequest sort_;
    Delegate<void()> columnsChanged_;
};

} // namespace rocks::ui
