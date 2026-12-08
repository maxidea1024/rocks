#pragma once

#include <UiCore/Element.h>
#include <UiCore/Style.h>

// 도킹 탭 머리다(UE SDockTab의 탭 부분, Docs/Design/UiToolkit 9.1절 UW4). 사용자가 준 머리 내용을
// 탭 여백 안에 두고, 선택·올림 상태에 따라 탭 brush를 그리며 자식 전경색을 정한다. 내용이 탭 밖에
// 그리지 않게 자른다. DockManager만 만든다. 탭 스타일은 값으로 들고 ApplyStyles가 활성
// "Docking.Tab"을 따른다(머리는 다른 관리자로 옮겨질 수 있어 관리자를 가리키지 않는다 — 42.7절
// UWS3c2).
namespace rocks::ui {

class Button;
class TextShaper;

class DockTabHeader final : public Element {
    ROCKS_UI_ELEMENT(DockTabHeader, Element)

public:
    DockTabHeader(Allocator& allocator, const DockTabStyle& style) noexcept;

    // 탭 묶음에서 앞에 보이는 탭인지다(UE SDockTab::IsForeground).
    void SetForeground(bool foreground) noexcept;
    bool IsForeground() const noexcept;
    bool IsHovered() const noexcept;
    // 닫기 버튼을 단다(앞 탭이거나 포인터가 올라온 탭에만 보인다 — 6.1절). onClose는 버튼 누름
    // 콜백이라 그 안에서 이 머리를 지우면 안 된다(DockManager는 다음 프레임에 닫는다).
    // shaper가 있으면 닫기 버튼에 툴팁 "Close Tab"을 단다(UE SDockTab 743–757행 — 6.1절).
    Result<void> AddCloseButton(Delegate<void()>&& onClose,
                                const SharedPtr<TextShaper>& shaper) noexcept;
    // 창 좌표 점이 보이는 닫기 버튼 위인지다(탭 끌기 시작을 막는 데 쓴다).
    bool IsCloseButtonAt(Vec2 windowPoint) const noexcept;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    ColorRef PaintForegroundColor(bool disabled) const noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 선택되었거나 포인터가 올라온 탭에만 닫기 버튼을 표시한다.
    void UpdateCloseButtonVisibility() noexcept;

    // 세로 배율을 곱한 탭 여백이다(UE SDockTab::GetTabPadding).
    Vec4 Padding() const noexcept;

    Allocator& allocator_;
    DockTabStyle style_;
    SharedPtr<Button> closeButton_;
    uint32 hoverCount_ = 0;
    bool foreground_ = false;
};

} // namespace rocks::ui
