#pragma once

#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Element.h>
#include <UiCore/Style.h>
#include <UiCore/VectorImageKey.h>

// 도킹 탭 머리다(UE SDockTab의 탭 부분, Docs/Design/UiToolkit 9.1절 UW4). 사용자가 준 머리 내용을
// 탭 여백 안에 두고, 선택·올림 상태에 따라 탭 brush를 그리며 자식 전경색을 정한다. 내용이 탭 밖에
// 그리지 않게 자른다. DockManager만 만든다. 탭 스타일은 값으로 들고 ApplyStyles가 활성 앱
// 스타일에서 DockTabLook의 값을 따른다(머리는 다른 관리자로 옮겨질 수 있어 관리자를 가리키지
// 않는다 — 42.7절 UWS3c2).
namespace rocks::ui {

class Button;
class DockSidebarButton;
class Frame;
class TextShaper;
class UiTimer;

class DockTabHeader final : public Element {
    ROCKS_UI_ELEMENT(DockTabHeader, Element)

public:
    DockTabHeader(Allocator& allocator, DockTabLook look, const DockTabStyle& style) noexcept;
    ~DockTabHeader() noexcept override;

    // 다른 영역으로 옮겨질 때 그 영역의 모양과 스타일을 받는다.
    void SetLook(DockTabLook look, const DockTabStyle& style) noexcept;

    // 탭 묶음에서 앞에 보이는 탭인지다(UE SDockTab::IsForeground).
    void SetForeground(bool foreground) noexcept;
    bool IsForeground() const noexcept;
    bool IsHovered() const noexcept;
    // 이 탭을 앱 전체에서 지금 쓰는 탭으로 삼는다(UE FGlobalTabmanager::SetActiveTab). 앞의 것은
    // 그만둔다. 메이저 탭이면 아무것도 하지 않는다(UE CanSetAsActiveTab).
    void MakeCurrent() noexcept;
    // 지금 쓰는 탭을 비운다(탭 끌기 시작, 서랍 닫힘).
    static void ClearCurrent() noexcept;
    bool IsCurrent() const noexcept;
    // 사이드바에 접은 동안 표시를 대신 그리는 단추다(없으면 null). 단추를 없애기 전에 푼다.
    void SetSidebarButton(DockSidebarButton* button) noexcept;
    // 닫기 버튼을 단다(앞 탭이거나 포인터가 올라온 탭에만 보인다 — 6.1절). onClose는 버튼 누름
    // 콜백이라 그 안에서 이 머리를 지우면 안 된다(DockManager는 다음 프레임에 닫는다).
    // shaper가 있으면 닫기 버튼에 툴팁 "Close Tab"을 단다(UE SDockTab 743–757행 — 6.1절).
    Result<void> AddCloseButton(Delegate<void()>&& onClose,
                                const SharedPtr<TextShaper>& shaper) noexcept;
    // 이름 앞에 그리는 아이콘(16×16, 전경색)을 정한다(UE SDockTab::SetTabIcon). 빈 키면 아이콘과
    // 그 자리를 없앤다. 오류는 요소 만들기의 것이다.
    Result<void> SetIcon(VectorImageKey icon) noexcept;
    // 아이콘 색이다(UE SDockTab::IconColor). 비면 전경색이다. 앞에 있거나 올린 탭이 아니면 70%로
    // 흐려진다.
    Result<void> SetIconColor(Optional<LinearColor> color) noexcept;
    // 이름을 숨기고 아이콘만 가운데에 보인다(DockManager::SetTabNameHidden). name은 접근 이름이
    // 된다. 실패하면 이름이 보이는 채로 남는다.
    Result<void> SetNameHidden(bool hidden, const Text& name) noexcept;
    // 무언가를 끌면서 이 탭 위에 DockTabDragActivateSeconds 동안 머물면 부른다(UE
    // SDockTab::OnDragEnter). 탭을 앞으로 가져와 그 내용에 놓을 수 있게 한다. 콜백 안에서 이 머리를
    // 지우면 안 된다.
    void SetOnDragActivate(Delegate<void()>&& activate) noexcept;
    bool IsNameHidden() const noexcept {
        return nameHidden_;
    }

    // 탭을 깜빡인다(UE SDockTab::FlashTab — DockTabFlashSeconds 동안 두 번, 점점 흐려진다). 이미
    // 깜빡이면 처음부터 다시다. 트리에 붙지 않았으면 아무것도 하지 않는다.
    void Flash() noexcept;
    // 지금 깜빡임 세기다(0 = 깜빡이지 않음).
    float FlashOpacity() const noexcept;
    // 창 좌표 점이 보이는 닫기 버튼 위인지다(탭 끌기 시작을 막는 데 쓴다).
    bool IsCloseButtonAt(Vec2 windowPoint) const noexcept;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnDragEnter(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    ColorRef PaintForegroundColor(bool disabled) const noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 선택되었거나 포인터가 올라온 탭에만 닫기 버튼을 표시한다.
    void UpdateCloseButtonVisibility() noexcept;
    // 지금 아이콘과 색의 brush다.
    StyleBrush IconBrush() const noexcept;
    void UpdateIconOpacity() noexcept;

    // 지금 쓰는 탭인지가 바뀌었다. 다시 그리고 사이드바 단추에 옮긴다.
    void RefreshCurrent() noexcept;
    // 세로 배율을 곱한 탭 여백이다(UE SDockTab::GetTabPadding).
    Vec4 Padding() const noexcept;
    // 탭 이름이다(숨겼으면 null).
    Element* ShownName() const noexcept;

    Allocator& allocator_;
    DockTabLook look_;
    DockTabStyle style_;
    SharedPtr<Button> closeButton_;
    SharedPtr<Frame> icon_;
    VectorImageKey iconKey_{};
    Optional<LinearColor> iconColor_{};
    DockSidebarButton* sidebarButton_ = nullptr;
    // 깜빡이는 동안의 프레임 타이머와 지난 시간(초)이다.
    SharedPtr<UiTimer> flashTimer_;
    // 끌기가 탭 위에 머무는 동안의 타이머와 다 머물렀을 때 부를 것이다.
    SharedPtr<UiTimer> dragTimer_;
    Delegate<void()> onDragActivate_;
    double flashSeconds_ = 0.0;
    uint32 hoverCount_ = 0;
    bool foreground_ = false;
    bool nameHidden_ = false;
};

} // namespace rocks::ui
