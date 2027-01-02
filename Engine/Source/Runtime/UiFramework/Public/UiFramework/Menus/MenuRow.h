#pragma once

#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class MenuPanel;

// 펼친 메뉴의 한 항목이다(UE SMenuEntryBlock — Docs/Design/UiToolkit 9.1절 UW7c). 한 줄은
// [아이콘·체크 칸][라벨][단축키][하위 메뉴 표시]이고 강조는 Primary 둥근 바탕이다. 하위 메뉴가
// 있으면 오른쪽에 하위 메뉴를 열고(MenuAnchor), 없으면 누름·Enter가 동작을 실행한 뒤 메뉴 전체를
// 닫는다. canExecute가 거짓이면 비활성으로 그린다(열 때 평가한다). 체크·라디오는 그릴 때
// isChecked를 묻는다.
//
// 강조 하나(R2): 포인터를 올리면 초점이 이 항목으로 오고(Pointer), 강조는 hover·키보드 초점·열린
// 하위 메뉴(패널에서 다른 항목을 hover하지 않는 동안 — UE ShouldSubMenuAppearHovered) 중 하나다.
// 초점은 외곽선 대신 이 강조로 보인다(Windows 메뉴).
class ROCKS_UIFRAMEWORK_API MenuRow final : public MenuAnchor {
    ROCKS_UI_ELEMENT(MenuRow, MenuAnchor)

public:
    // 메뉴 항목 역할이다(Docs/Design/UiToolkit 32.4절 — 체크 항목은 checked 상태를 함께 알린다).
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    // 하위 메뉴 항목은 Expand·Collapse(펼치면 첫 항목으로 초점이 간다), 체크 항목은 Toggle, 그 밖은
    // Invoke다.
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    struct Args {
        SharedPtr<TextLabel> label{};
        // 단축키 글자(Small)다. 없으면 칸을 비운다.
        SharedPtr<TextLabel> keybinding{};
        // 이름 아래의 둘째 줄이다(MenuAction::description).
        SharedPtr<TextLabel> description{};
        MenuCheckKind check = MenuCheckKind::None;
        Delegate<bool()> isChecked{};
        // 일부만 켜졌는지다(MenuAction::isUndetermined).
        Delegate<bool()> isUndetermined{};
        Delegate<bool()> canExecute{};
        Delegate<void()> execute{};
        // 있으면 하위 메뉴 항목이다(그 메뉴를 만드는 factory).
        MenuFactory subMenu{};
        // 아이콘 칸 그림이다. 체크 표시가 있으면 그 옆에 칸을 하나 더 둔다.
        VectorImageKey icon{};
        // 아이콘 위 겹침 그림과 색이다(MenuAction::overlayIcon — 비면 없음).
        VectorImageKey overlayIcon{};
        ColorRef overlayColor{ColorSource::Foreground};
        // 항목에 머무르면 보이는 설명이다(명령 설명). 문맥의 레이블 factory로 글자 툴팁을 만든다(열
        // 때 묶으므로 그 창의 언어다). 비면(Text::IsEmpty) 툴팁이 없다.
        Text toolTip{};
        // 툴팁을 열 때의 상태 글이다(MenuAction::describe).
        Delegate<Text()> describe{};
        // 고른 뒤에도 메뉴를 열어 둔다(MenuAction::keepsMenuOpen).
        bool keepsMenuOpen = false;
        // 고를 수 있지만 흐리게 그린다(MenuAction::isDimmed).
        bool isDimmed = false;
    };

    MenuRow(Allocator& allocator, const SharedPtr<MenuContext>& context) noexcept;
    Result<void> Construct(Args&& args) noexcept;

    bool HasSubMenu() const noexcept;
    bool IsChecked() const noexcept;
    // 일부만 켜진 체크 항목인지다(켜졌으면 거짓).
    bool IsUndetermined() const noexcept;
    MenuCheckKind CheckKind() const noexcept;
    StringView LabelText() const noexcept;
    // 아이콘 위 겹침 그림과 그 색이다(Args::overlayIcon — 없으면 빈 키).
    VectorImageKey OverlayIcon() const noexcept;
    ColorRef OverlayColor() const noexcept;
    // 단축키 칸에 묶인 Text의 사본이다(KeyChordText 결과 — 할당 없음). 단축키가 없으면 비어 있는
    // Text(IsValid 거짓)다. 확인 코드는 같은 chord의 KeyChordText와 IsIdentical로 비교한다.
    //
    // 사용 예:
    //   CHECK(row.KeybindingText().IsIdentical(KeyChordText(chord).Value()));
    Text KeybindingText() const noexcept;
    VectorImageKey Icon() const noexcept;
    bool IsDimmed() const noexcept;
    bool IsHighlighted() const noexcept override;
    // 이 항목의 체크 표시가 차지하는 크기다(없으면 0).
    Vec2 CheckSize() const noexcept;
    // 메뉴 패널이 정한 체크 칸의 크기다. 한 메뉴의 모든 항목이 같은 값을 받아 이름이 나란하다.
    void SetCheckColumn(Vec2 size) noexcept;
    // 메뉴 패널이 hover·키보드 처리를 위해 연결한다.
    void SetPanel(MenuPanel* panel) noexcept;
    // 누름·Enter와 같다(하위 메뉴면 열고, 아니면 메뉴 전체를 닫고 실행). 막대 버튼을 누른 채
    // 끌어 이 항목에서 놓을 때(R8)·글자 점프(R10)가 부른다.
    void Invoke() noexcept;
    // 하위 메뉴를 열고 그 첫 항목에 키보드 초점을 둔다(오른쪽·Enter).
    Result<void> OpenSubMenuFocused(uint32 user) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    Optional<bool> OnQueryShowFocus(FocusCause cause) const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    // 체크 표시와 아이콘을 함께 보이는 항목인지다(칸이 둘이다).
    bool HasBothColumns() const noexcept;
    float IconColumnWidth() const noexcept;
    float CheckColumnWidth() const noexcept;
    // 체크 표시를 middle 높이에 그린다.
    Result<void> PaintCheck(PaintList& list, float middle, int32 layer) const noexcept;
    float TrailingWidth() const noexcept;
    float ContentOffsetY() const noexcept;
    // 이름과 설명을 쌓은 크기다.
    Vec2 TextSize() const noexcept;
    // 하위 메뉴가 닫힐 때 초점이 그 안에 있었으면 이 항목으로 되돌린다.
    void OnSubMenuOpenChanged(bool open) noexcept;

    SharedPtr<MenuContext> context_;
    SharedPtr<TextLabel> label_;
    SharedPtr<TextLabel> keybinding_;
    SharedPtr<TextLabel> description_;
    MenuCheckKind check_ = MenuCheckKind::None;
    Vec2 checkColumn_{};
    Delegate<bool()> isChecked_;
    Delegate<bool()> isUndetermined_;
    bool keepsMenuOpen_ = false;
    bool isDimmed_ = false;
    Delegate<void()> execute_;
    VectorImageKey icon_{};
    VectorImageKey overlayIcon_{};
    ColorRef overlayColor_{ColorSource::Foreground};
    Text toolTip_;
    Delegate<Text()> describe_;
    bool hasSubMenu_ = false;
    MenuPanel* panel_ = nullptr;
};

} // namespace rocks::ui
