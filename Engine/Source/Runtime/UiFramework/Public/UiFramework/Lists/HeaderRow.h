#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/HeaderRowStyle.h>
#include <UiFramework/Layout/SplitterResizeMode.h>
#include <UiFramework/Lists/HeaderColumnArgs.h>
#include <UiFramework/Lists/ColumnSortPriority.h>
#include <UiFramework/Lists/HeaderColumnLayout.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class HeaderColumnCell;
class MenuBuilder;
class Splitter;
class TextShaper;

// 목록 위 열 머리다(Docs/Design/UiToolkit 26.5절 — UE SHeaderRow). 열마다 머리 칸(글자·정렬 화살표)
// 을 두고 열 경계는 분할 막대(Fill 모드, 경계 두께 1)로 끈다 — 채움 열은 무게, 고정 열은 끌 수
// 없고, 수동 열은 폭을 끈다. 머리를 누르면 정렬 요청(없음 → 오름, 그 뒤 내림 ↔ 오름 — UE
// ApplySortMode) 이고 앱이 정렬한 뒤 SetSortMode로 상태를 돌려 둔다. 행은 ColumnLayout(머리 로컬
// x·폭)으로 같은 자리에 칸을 놓고, 폭·보이기가 바뀌면 열 바뀜 콜백을 받는다. 열 선택을 켜면
// 머리에서 오른쪽 버튼을 놓은 자리에 열 메뉴("Select: All/None"과 열마다 보이기 체크 — UE
// bCanSelectGeneratedColumn·OnGenerateSelectColumnsSubMenu)를 연다. 스타일 키 "TableView.Header".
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
    // 여러 열 정렬의 요청이다(열 번호, 요청한 다음 상태, 차례).
    using MultiSortRequest = Delegate<void(usize, ColumnSortMode, ColumnSortPriority)>;
    // 열의 데이터가 요구하는 최대 폭(UI 단위)이다. 빈 목록이면 0, 측정 실패면 오류를 반환한다.
    using ColumnContentWidthQuery = Delegate<Result<float>(usize)>;

    HeaderRow(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~HeaderRow() noexcept override;

    // 분할 막대를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument다. Independent에서는 수동 열의 오른쪽 끝을 끌어 그 열의 폭만 바꾼다.
    Result<void> Initialize(float fontSize,
                            SplitterResizeMode resizeMode = SplitterResizeMode::Fill) noexcept;
    // 열을 뒤에 더하고 그 번호다. id가 비었거나 겹치면 InvalidArgument, 폭·최소가 0 이상 유한수가
    // 아니면 InvalidArgument다.
    Result<usize> AddColumn(const HeaderColumnArgs& args) noexcept;
    usize ColumnCount() const noexcept;
    Optional<usize> FindColumn(StringView id) const noexcept;
    StringView ColumnId(usize column) const noexcept;
    Result<void> SetSortMode(usize column, ColumnSortMode mode) noexcept;
    ColumnSortMode GetSortMode(usize column) const noexcept;
    // 열의 정렬 차례다(기본 Primary). 보조면 화살표가 겹이다. 범위 밖은 InvalidArgument다.
    Result<void> SetSortPriority(usize column, ColumnSortPriority priority) noexcept;
    ColumnSortPriority GetSortPriority(usize column) const noexcept;
    // 숨길 수 없는 열을 숨기면 InvalidArgument다.
    Result<void> SetColumnVisible(usize column, bool visible) noexcept;
    bool IsColumnVisible(usize column) const noexcept;
    bool IsColumnHideable(usize column) const noexcept;
    // 마지막 배치의 열 자리다(머리 로컬). 범위 밖은 보이지 않는 빈 값이다.
    HeaderColumnLayout ColumnLayout(usize column) const noexcept;
    // 오른쪽에 비울 막대 칸(논리 픽셀)이다(UE SetAssociatedVerticalScrollBar — 아래 목록 막대의
    // Reserve 칸만큼 열을 줄여 행 칸과 맞춘다. ListView::SetHeaderRow가 배치 때 맞춘다). 바뀌면
    // 다시 배치하고 열 바뀜 콜백을 부른다(행이 다시 놓이게). 음수·유한하지 않은 값은
    // InvalidArgument다.
    Result<void> SetScrollBarReserve(float width) noexcept;
    float GetScrollBarReserve() const noexcept;

    void SetOnSort(SortRequest&& callback) noexcept;
    // 여러 열 정렬을 받는다(UE SHeaderRow::Column SortPriority). 묶으면 SetOnSort 대신 이것을
    // 부른다. 정렬하지 않던 열을 Shift를 누른 채 누르면 Secondary로 요청하고, 이미 정렬한 열은 제
    // 차례를 지킨다. Shift 없이 누르면 늘 Primary다. 앱은 요청대로 행을 정렬하고 열마다
    // SetSortMode·SetSortPriority로 상태를 돌려 둔다 — 새 주 정렬이면 앞의 주·보조 정렬을 None으로,
    // 새 보조 정렬이면 앞의 보조 정렬만 None으로 바꾼다.
    //
    // 사용 예:
    //   header->SetOnMultiSort(HeaderRow::MultiSortRequest::CreateLambda(
    //       [this](usize column, ColumnSortMode mode, ColumnSortPriority priority) noexcept {
    //           SortRows(column, mode, priority);
    //       }));
    void SetOnMultiSort(MultiSortRequest&& callback) noexcept;
    // 구분선을 두 번 누르면 왼쪽 열을 헤더와 데이터 중 더 넓은 쪽에 맞춘다.
    // 콜백이 없거나 측정에 실패하면 현재 너비를 유지한다.
    void SetOnGetColumnContentWidth(ColumnContentWidthQuery&& query) noexcept;
    // 열 너비·보이기가 바뀌면 부른다(끌기·열 선택 메뉴·SetColumnVisible). 콜백 안에서
    // ColumnLayout은 아직 앞 배치 값이다 — 새 값은 다음 배치 뒤에 유효하므로 행은 다시 배치만
    // 요청한다(InvalidateArrangement).
    void SetOnColumnsChanged(Delegate<void()>&& callback) noexcept;
    // 머리 칸 누름과 같은 정렬 요청이다(시험·키보드). secondary는 Shift를 누른 누름이다.
    void RequestSort(usize column, bool secondary = false) noexcept;
    // 열 선택 메뉴를 쓸지다(UE bCanSelectGeneratedColumn, 기본 끔).
    void SetCanSelectColumns(bool enabled) noexcept;
    // 오른쪽 버튼 놓기와 같다: 머리 로컬 지점에 열 메뉴를 연다(초점은 메뉴로). 열 선택이 꺼졌으면
    // NotReady, 그 밖의 실패는 MenuAnchor::OpenAt과 같다.
    Result<void> OpenColumnMenu(Vec2 local, uint32 user = 0) noexcept;
    // 열 메뉴 자리 anchor다(시험 — 열렸는지·메뉴 내용). Initialize 전이면 nullptr이다.
    MenuAnchor* ColumnMenu() const noexcept;
    // 열 하나의 메뉴 단추를 둔다(UE SHeaderRow::Column OnGetMenuContent): 머리 칸 오른쪽 끝의 세로
    // 점 셋이고, 머리 칸에 마우스가 있거나 메뉴가 열려 있을 때만 보인다. 머리 글자나 요소는 남은
    // 폭을 채운다. makeMenu는 열 때마다 메뉴를 만든다. 묶이지 않은 함수면 단추를 없앤다. makeMenu가
    // 붙잡은 것은 머리보다 오래 살거나 빈 함수로 먼저 끊는다. 오류: 범위 밖 InvalidArgument, 할당
    // 실패(그대로다).
    //
    // 사용 예:
    //   (void)header.SetColumnMenu(2, MenuAnchor::MenuFactory::CreateRaw(this, &Tree::MakeMenu));
    Result<void> SetColumnMenu(usize column, MenuAnchor::MenuFactory&& makeMenu) noexcept;
    // 열의 메뉴 단추다. 없거나 범위 밖이면 null이다.
    MenuAnchor* ColumnMenuButton(usize column) const noexcept;
    // 열 하나의 메뉴 끝에 구분선과 "Select Columns" 하위 메뉴를 더한다(UE SHeaderRow가 열 메뉴에
    // 붙이는 것). SetColumnMenu의 함수 안에서 부른다. 열 선택이 꺼졌으면 하는 일이 없다. 머리는 그
    // 메뉴보다 오래 산다.
    //
    // 사용 예(SetColumnMenu에 준 함수 안):
    //   MenuBuilder menu(context, header.ColumnMenuButton(2));
    //   menu.AddEntry(...);
    //   header.AddSelectColumnsMenu(menu);
    void AddSelectColumnsMenu(MenuBuilder& menu) noexcept;
    // 모든 열이 보이면 숨길 수 있는 열을 모두 숨기고, 아니면 모두 보인다(UE ToggleAllColumns —
    // 메뉴 첫 항목).
    void ToggleAllColumns() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;

private:
    struct Column {
        explicit Column(Allocator& allocator) noexcept : id(allocator) {
        }

        String id;
        Text label;
        Text toolTip;
        HeaderColumnSizing sizing = HeaderColumnSizing::Fill;
        float width = 1.0f;
        bool sortable = true;
        ColumnSortMode sortMode = ColumnSortMode::None;
        ColumnSortPriority sortPriority = ColumnSortPriority::Primary;
        bool hideable = true;
        bool visible = true;
        SharedPtr<HeaderColumnCell> cell;
    };

    void ApplyStyles(const UiHostServices& host) noexcept override;
    void ApplyHeaderStyle() noexcept;
    void HandleClicked(usize column) noexcept;
    void HandleResized(usize column, float value) noexcept;
    Optional<Vec2> MeasureColumn(usize column) noexcept;
    Result<SharedPtr<Element>> MakeColumnMenu() noexcept;
    void FillSelectColumnsMenu(MenuBuilder& menu) noexcept;
    // 숨길 수 있는 열만 본다(UE GetSelectAllColumnsCheckState).
    bool AreAllColumnsVisible() const noexcept;
    bool AreSomeColumnsVisible() const noexcept;
    bool HasHideableColumn() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    HeaderRowStyle style_;
    SharedPtr<Splitter> splitter_;
    SharedPtr<MenuAnchor> columnMenu_;
    bool canSelectColumns_ = false;
    Array<Column> columns_;
    SortRequest sort_;
    MultiSortRequest multiSort_;
    ColumnContentWidthQuery contentWidth_;
    Delegate<void()> columnsChanged_;
    float scrollBarReserve_ = 0;
    // 마지막 보이는 열의 오른쪽 끝이다(로컬 — 그 오른쪽 빈 자리를 열 바탕으로 칠한다).
    float columnsEnd_ = 0;
};

} // namespace rocks::ui
