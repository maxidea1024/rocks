#pragma once

#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

// 선택 값의 표현과 메뉴 행의 표현을 생성기로 분리한다. 생성기는 매번 부모 없는 새 Element를
// 반환해야 한다. 선택 인덱스 -1은 선택 해제다. 열려 있는 동안 방향키로 이동하고 Enter로 확정한다.
// 모양은 ComboBoxStyle(UE "ComboBox")과 행 스타일(UE "ComboBox.Row")이다(Docs/Design/UiToolkit
// 23.2절). 모양·화살표·크기는 기반 ComboButton이다(UE SComboBox : SComboButton).
class ROCKS_UIFRAMEWORK_API ComboBox final : public ComboButton {
    ROCKS_UI_ELEMENT(ComboBox, ComboButton)

public:
    using MakeOption = Delegate<Result<SharedPtr<Element>>(usize, bool)>;
    // 펼침 목록 위에 둘 Element를 만든다(검색 상자 등 — Docs/Design/UiToolkit 41.1절). 펼칠
    // 때마다 새로 부르며, 돌려준 Element는 부모가 없어야 한다(null·부모 있음은 InvalidArgument로
    // 펼치기 실패). 머리가 있으면 눌러 펼쳐도 초점이 머리 안 첫 초점 요소로 간다
    // (SetFocusMenuOnOpen). 캡처한 대상은 콤보보다 오래 살아야 한다.
    //
    // 사용 예:
    //   combo->Construct({.count = names.Size(),
    //                     .makeOption = ...,
    //                     .makeHeader = ComboBox::MakeHeader::CreateRaw(this,
    //                     &Owner::MakeSearch)});
    using MakeHeader = Delegate<Result<SharedPtr<Element>>()>;
    // 펼침 목록 행을 꾸민다(Docs/Design/UiToolkit 31.7절 개정 3): 행을 만들어 내용을 넣은 뒤 목록에
    // 붙이기 전에 (선택지 번호, 행)으로 부른다. 행에 거는 것(툴팁 등)을 위한 자리다 — 내용은
    // HitTestInvisible이라 hover·누름은 행이 받는다. 실패를 돌려주면 목록을 열지 못한다(그 오류).
    // 행은 목록이 닫히면 버려지므로 행을 붙잡지 않는다. 캡처한 대상은 콤보보다 오래 살아야 한다.
    //
    // 사용 예:
    //   .decorateRow = ComboBox::DecorateRow::CreateLambda(
    //       [this](usize index, Element& row) noexcept {
    //           return SetTextToolTip(row, allocator_, shaper_, tips_[index]);
    //       })
    using DecorateRow = Delegate<Result<void>(usize, Element&)>;
    // 고름이 없을 때(-1) 머리에 둘 Element를 만든다(예: "Multiple Values" 글자). 부를 때마다 부모
    // 없는 새 Element를 돌려주고, 빈 참조면 머리를 비운다. 캡처한 대상은 콤보보다 오래 살아야 한다.
    using MakeEmpty = Delegate<Result<SharedPtr<Element>>()>;
    struct Args {
        usize count = 0;
        int32 selected = -1;
        MakeOption makeOption{};
        // 비우면 머리 없음이다.
        MakeHeader makeHeader{};
        Delegate<void(int32, SelectionCause)> onSelectionChanged{};
        Delegate<void()> onOpening{};
        float maxListHeight = 450;
        // 비우면 행을 꾸미지 않는다.
        DecorateRow decorateRow{};
        // 비우면 고름이 없을 때 머리가 빈칸이다.
        MakeEmpty makeEmpty{};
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
    // 머리 표시를 지금 고름으로 다시 만든다(고름·목록·사건은 그대로다 — makeEmpty가 보일 글이
    // 바뀐 뒤 부른다). 실패하면 이전 표시가 남는다.
    Result<void> RefreshDisplay() noexcept;
    Result<void> SetMaxListHeight(float height) noexcept;
    int32 SelectedIndex() const noexcept;
    // 펼친 목록에서 키보드로 옮긴 강조 행이다(닫혀 있으면 -1).
    int32 HighlightedIndex() const noexcept;
    // 항목 거르기다(41.1절 — UE SSearchableComboBox): filter(번호)가 거짓인 행은 접힌다. 비우면
    // 모두 보인다. 펼칠 때와 RefreshOptionFilter 때 부른다(캡처한 대상은 콤보보다 오래 산다). 닫힌
    // 콤보의 ↑↓(선택 바꾸기)는 거르기를 보지 않는다.
    //
    // 사용 예:
    //   combo->SetOptionFilter(Delegate<bool(usize)>::CreateLambda(
    //       [this](usize i) noexcept { return names_[i].View().Contains(query_.View()); }));
    //   combo->RefreshOptionFilter(true);   // 글자가 바뀌면 첫 일치를 강조
    void SetOptionFilter(Delegate<bool(usize)>&& filter) noexcept;
    // 펼친 목록에 거르기를 적용한다. highlightFirst면 강조를 첫 보이는 행으로 옮기고(UE: 검색
    // 글자가 바뀌면 거른 첫 항목), 아니면 강조가 거른 행일 때만 옮긴다. 보이는 행이 없으면 강조
    // 없음(-1)이다.
    void RefreshOptionFilter(bool highlightFirst = false) noexcept;
    bool IsOptionVisible(usize index) const noexcept;
    // 머리(검색 상자)가 받은 키를 목록으로 넘긴다: 보이는 행 사이로 강조를 step만큼(음수는 위)
    // 옮긴다(끝에서 멈춘다). 강조가 없으면 첫(아래로)·마지막(위로) 보이는 행부터다.
    // SelectHighlighted는 강조 행을 고른다(강조가 없거나 거른 행이면 NotFound).
    void MoveHighlight(int32 step) noexcept;
    // 강조를 index로 옮긴다(-1은 강조 없음). 닫힌 목록, 범위 밖이나 거른 행이면 강조 없음이다.
    // RefreshOptionFilter가 고른 첫 보이는 행이 알맞지 않을 때 쓴다(늘 보이는 고정 항목 등).
    //
    // 사용 예:
    //   combo->RefreshOptionFilter(true);
    //   combo->SetHighlighted(firstMatch);
    void SetHighlighted(int32 index) noexcept;
    Result<void> SelectHighlighted(SelectionCause cause) noexcept;
    // 펼침 목록 행 모양이다(UE "ComboBox.Row"). 부르지 않으면 활성 앱 스타일의 "ComboBox.Row"다.
    void SetRowStyle(const TableRowStyle& style) noexcept;
    const TableRowStyle& GetRowStyle() const noexcept;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

private:
    // 기반 콤보 모양을 맞춘 뒤 행 모양을 테마에서 찾는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 행 버튼 모양이다(행 스타일과 행 여백에서 만든다).
    ButtonStyle RowButtonStyle() const noexcept;
    Result<SharedPtr<Element>> MakeMenu() noexcept;
    Result<void> SetDisplay(int32 index) noexcept;
    void Highlight(int32 index) noexcept;
    Allocator& allocator_;
    float maxListHeight_ = 450;
    WeakPtr<SizeBox> menuBounds_;
    WeakPtr<ScrollView> scroll_;
    MakeOption makeOption_;
    MakeHeader makeHeader_;
    DecorateRow decorateRow_;
    MakeEmpty makeEmpty_;
    Delegate<bool(usize)> filter_;
    Delegate<void(int32, SelectionCause)> selectionChanged_;
    usize count_ = 0;
    int32 selected_ = -1;
    int32 highlighted_ = -1;
    Array<WeakPtr<Button>> rows_;
    TableRowStyle rowStyle_ = DefaultComboBoxRowStyle();
    bool rowStyleExplicit_ = false;
    bool changing_ = false;
};

} // namespace rocks::ui
