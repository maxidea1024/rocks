#pragma once

#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

// 선택 값의 표현과 메뉴 행의 표현을 생성기로 분리한다. 생성기는 매번 부모 없는 새 Element를
// 반환해야 한다. 선택 인덱스 -1은 선택 해제다. 열려 있는 동안 방향키로 이동하고 Enter로 확정한다.
// 모양은 ComboBoxStyle(UE "ComboBox")과 행 스타일(UE "ComboBox.Row")이다(Docs/Design/UiToolkit
// 23.2절). 크기는 내용 + 버튼 여백 + 화살표 칸이다(고정 크기 없음 — UE SComboButton).
class ROCKS_UIFRAMEWORK_API ComboBox final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ComboBox, MenuAnchor)

public:
    using MakeOption = Delegate<Result<SharedPtr<Element>>(usize, bool)>;
    struct Args {
        usize count = 0;
        int32 selected = -1;
        MakeOption makeOption{};
        Delegate<void(int32, SelectionCause)> onSelectionChanged{};
        Delegate<void()> onOpening{};
        float maxListHeight = 450;
        ElementArgs common{};
    };

    Result<void> Construct(Args&& args) noexcept;
    explicit ComboBox(Allocator& allocator) noexcept;
    void SetOptionFactory(MakeOption&& factory) noexcept;
    // 선택이 바뀌면 (새 인덱스, 까닭)으로 부른다(UE SComboBox OnSelectionChanged — 같은 항목을 다시
    // 고르면 부르지 않는다). 선택 항목이 지워져 해제되면 (-1, Direct)다.
    void SetOnSelectionChanged(Delegate<void(int32, SelectionCause)>&& callback) noexcept;
    // 외부에서 네이티브 참조를 계속 보유해도 해제된 게임 모델을 다시 호출하지 않는다.
    void DisconnectModel() noexcept;
    Result<void> Refresh(usize count, int32 selected) noexcept;
    // 항목 추가·삭제 후 같은 선택 항목의 인덱스만 갱신한다. 선택이 제거되면 -1을 넘긴다 — 선택이
    // 있었으면 해제 사건 (-1, Direct)를 보낸다(UE UComboBoxString::RemoveOption → ClearSelection →
    // SListView::ClearSelection의 Direct 통지).
    void UpdateOptions(usize count, int32 selected) noexcept;
    // index를 고른다(-1은 해제). 바뀌었으면 사건을 cause와 함께 보낸다.
    Result<void> Select(int32 index, SelectionCause cause = SelectionCause::Direct) noexcept;
    Result<void> SetMaxListHeight(float height) noexcept;
    int32 SelectedIndex() const noexcept;
    // 펼친 목록에서 키보드로 옮긴 강조 행이다(닫혀 있으면 -1).
    int32 HighlightedIndex() const noexcept;
    // 콤보 모양이다(UE FComboBoxStyle). 부르지 않으면 활성 앱 스타일의 "ComboBox"(없으면
    // DefaultComboBoxStyle)다(20.11절). 버튼 brush·여백이 잘못되면 InvalidArgument다. 버튼 모양
    // (Button::GetStyle)은 comboButton.button이다.
    Result<void> SetComboStyle(const ComboBoxStyle& style) noexcept;
    const ComboBoxStyle& GetComboStyle() const noexcept;
    // 펼침 목록 행 모양이다(UE "ComboBox.Row"). 부르지 않으면 활성 앱 스타일의 "ComboBox.Row"다.
    void SetRowStyle(const TableRowStyle& style) noexcept;
    const TableRowStyle& GetRowStyle() const noexcept;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    // 버튼 위 오른쪽에 아래 화살표를 그린다(UE SComboButton 오른쪽 칸 — 전경색 tint, 세로 가운데).
    // 화살표 자리는 내용 여백으로 비워 둔다.
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 내용과 화살표 칸 중 높은 쪽에 버튼 여백을 더한다(UE SComboButton 가로 상자 — 화살표 슬롯도
    // 높이를 정한다).
    Vec2 ComputeDesiredSize(float scale) const noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<void> ApplyComboStyle(const ComboBoxStyle& style) noexcept;
    // 행 버튼 모양이다(행 스타일과 행 여백에서 만든다).
    ButtonStyle RowButtonStyle() const noexcept;
    // 화살표 칸 폭이다(화살표 여백 + 이미지 폭).
    float ArrowZone() const noexcept;
    Result<SharedPtr<Element>> MakeMenu() noexcept;
    Result<void> SetDisplay(int32 index) noexcept;
    void Highlight(int32 index) noexcept;
    Allocator& allocator_;
    float maxListHeight_ = 450;
    WeakPtr<SizeBox> menuBounds_;
    WeakPtr<ScrollView> scroll_;
    MakeOption makeOption_;
    Delegate<void(int32, SelectionCause)> selectionChanged_;
    usize count_ = 0;
    int32 selected_ = -1;
    int32 highlighted_ = -1;
    Array<WeakPtr<Button>> rows_;
    ComboBoxStyle comboStyle_ = DefaultComboBoxStyle();
    TableRowStyle rowStyle_ = DefaultComboBoxRowStyle();
    bool comboStyleExplicit_ = false;
    bool rowStyleExplicit_ = false;
    bool changing_ = false;
};

} // namespace rocks::ui
