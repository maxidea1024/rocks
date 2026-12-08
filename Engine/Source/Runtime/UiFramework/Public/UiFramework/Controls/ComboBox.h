#pragma once

#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

// SetThemeComboStyle 대체 스타일을 내주는 함수다(ButtonStyleSource와 같은 규칙).
using ComboBoxStyleSource = const ComboBoxStyle& (*)() noexcept;

// 선택 값의 표현과 메뉴 행의 표현을 생성기로 분리한다. 생성기는 매번 부모 없는 새 Element를
// 반환해야 한다. 선택 인덱스 -1은 선택 해제다. 열려 있는 동안 방향키로 이동하고 Enter로 확정한다.
// 모양은 ComboBoxStyle(UE "ComboBox")과 행 스타일(UE "ComboBox.Row")이다(Docs/Design/UiToolkit
// 23.2절). 크기는 내용 + 버튼 여백 + 화살표 칸이다(고정 크기 없음 — UE SComboButton).
class ROCKS_UIFRAMEWORK_API ComboBox final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ComboBox, MenuAnchor)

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
    struct Args {
        usize count = 0;
        int32 selected = -1;
        MakeOption makeOption{};
        // 비우면 머리 없음이다.
        MakeHeader makeHeader{};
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
    Result<void> SelectHighlighted(SelectionCause cause) noexcept;
    // 콤보 모양이다(UE FComboBoxStyle). 부르지 않으면 활성 앱 스타일의 "ComboBox"(없으면
    // DefaultComboBoxStyle)다(20.11절). 버튼 brush·여백이 잘못되면 InvalidArgument다. 버튼 모양
    // (Button::GetStyle)은 comboButton.button이다.
    // SetThemeComboStyle 이름을 지운다.
    Result<void> SetComboStyle(const ComboBoxStyle& style) noexcept;
    // 활성 앱 스타일의 name 콤보 항목을 따르게 한다(Button::SetThemeStyle과 같은 규칙 —
    // Docs/Design/UiToolkit 42.7절 UWS5 리뷰 반영, 예: SetThemeComboStyle(SimpleComboBoxStyleName,
    // DefaultSimpleComboBoxStyle)). 붙지 않았거나 활성 집합에 없으면 fallback()이다. 붙은 뒤
    // 테마가 바뀌면 다시 찾는다. name은 복사한다. SetComboStyle을 부르면 이름을 지운다.
    // 오류: name이 비거나 fallback이 null이거나 찾은 값이 그릴 수 없으면 InvalidArgument, 이름 복사
    // 실패는 그 오류 — 실패하면 아무것도 바뀌지 않는다.
    Result<void> SetThemeComboStyle(StringView name, ComboBoxStyleSource fallback) noexcept;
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
    MakeHeader makeHeader_;
    Delegate<bool(usize)> filter_;
    Delegate<void(int32, SelectionCause)> selectionChanged_;
    usize count_ = 0;
    int32 selected_ = -1;
    int32 highlighted_ = -1;
    Array<WeakPtr<Button>> rows_;
    ComboBoxStyle comboStyle_ = DefaultComboBoxStyle();
    TableRowStyle rowStyle_ = DefaultComboBoxRowStyle();
    // SetThemeComboStyle 이름(복사본)과 대체 스타일이다(대체가 null이면 "ComboBox"·명시 규칙).
    String comboThemeName_;
    ComboBoxStyleSource comboThemeFallback_ = nullptr;
    bool comboStyleExplicit_ = false;
    bool rowStyleExplicit_ = false;
    bool changing_ = false;
};

} // namespace rocks::ui
