#pragma once

#include <Core/Text/String.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

// SetThemeComboStyle 대체 스타일을 내주는 함수다(ButtonStyleSource와 같은 규칙).
using ComboBoxStyleSource = const ComboBoxStyle& (*)() noexcept;

// 콤보 모양 메뉴 버튼이다(UE SComboButton — Docs/Design/RocksStrata 33.13절 5). 버튼은
// ComboBoxStyle(UE "ComboBox")의 comboButton 모양이고 오른쪽에 아래 화살표를 그린다. 누르면
// makeMenu가 지은 메뉴를 내용 아래(MenuPlacement::ComboBox)에 연다. 목록 고르기 콤보(ComboBox)가 이
// 것을 상속하고, 메뉴를 직접 짓는 칸(Inspector 에셋 칸 — Current Asset·Browse 메뉴)이 그대로 쓴다.
// 크기는 내용 + 버튼 여백 + 화살표 칸이다(고정 크기 없음).
//
// 사용 예:
//   auto combo = SharedPtr<ComboButton>::TryMake(allocator, allocator);
//   (void)combo.Value()->Construct(
//       {.content = label, .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this,
//       &Owner::MakeMenu)});
//
// 수명: makeMenu·onOpening이 캡처한 대상은 버튼보다 오래 살거나 DisconnectMenu로 끊는다.
class ROCKS_UIFRAMEWORK_API ComboButton : public MenuAnchor {
    ROCKS_UI_ELEMENT(ComboButton, MenuAnchor)

public:
    struct Args {
        ElementChild content{};
        MenuFactory makeMenu{};
        Delegate<void()> onOpening{};
        // 눌러 열 때도 초점을 메뉴 안 첫 초점 요소로 옮길지다(UE SComboButton
        // SetMenuContentWidgetToFocus — 메뉴에 검색 상자가 있으면 켠다).
        bool focusMenuOnOpen = false;
        // 메뉴를 여는 자리다(UE SComboButton MenuPlacement — 창 아래쪽 콤보는 Above 쪽).
        MenuPlacement placement = MenuPlacement::ComboBox;
        ElementArgs common{};
    };

    explicit ComboButton(Allocator& allocator) noexcept;
    ~ComboButton() noexcept override;

    // 내용·메뉴 함수를 둔다. 오류: MenuAnchor::Construct 오류.
    Result<void> Construct(Args&& args) noexcept;

    // 콤보 모양이다(UE FComboBoxStyle). 부르지 않으면 활성 앱 스타일의 "ComboBox"(없으면
    // DefaultComboBoxStyle)다(Docs/Design/UiToolkit 20.11절). 버튼 brush·여백이 잘못되면
    // InvalidArgument다. 버튼 모양(Button::GetStyle)은 comboButton.button이다.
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

    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    // 버튼 위 오른쪽에 아래 화살표를 그린다(UE SComboButton 오른쪽 칸 — 전경색 tint, 세로 가운데).
    // 화살표 자리는 내용 여백으로 비워 둔다.
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 내용과 화살표 칸 중 높은 쪽에 버튼 여백을 더한다(UE SComboButton 가로 상자 — 화살표 슬롯도
    // 높이를 정한다).
    Vec2 ComputeDesiredSize(float scale) const noexcept override;

protected:
    // 콤보 모양을 테마에서 다시 찾는다(명시 모양이면 그대로). 파생이 재정의하면 먼저 부른다.
    // Button::ApplyStyles는 부르지 않는다(버튼 모양은 콤보 모양이 정한다 — "Button" 키를 받지
    // 않는다).
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> ApplyComboStyle(const ComboBoxStyle& style) noexcept;
    // 화살표 칸 폭이다(화살표 여백 + 이미지 폭).
    float ArrowZone() const noexcept;

    Allocator& allocator_;
    ComboBoxStyle comboStyle_;
    // SetThemeComboStyle 이름(복사본)과 대체 스타일이다(대체가 null이면 "ComboBox"·명시 규칙).
    String comboThemeName_;
    ComboBoxStyleSource comboThemeFallback_ = nullptr;
    bool comboStyleExplicit_ = false;
};

} // namespace rocks::ui
