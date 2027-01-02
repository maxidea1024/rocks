#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Element.h>
#include <UiCore/Style.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class Frame;
class TextLabel;
class TextShaper;

// 사이드바에 접은 탭의 세로 단추다(Docs/Design/RocksStrata 44.4.4절 3 — UE STabDrawerButton).
// 위에서 아래로 아이콘·세로 이름·고정 단추를 두고, 왼쪽 줄은 아래에서 위로, 오른쪽 줄은 위에서
// 아래로 읽는다. 바탕은 탭 머리와 같은 brush를 바깥쪽으로 돌린 것이다(보통 없음, 올림 hovered, 열림
// foreground). 고정 단추는 고정했거나 올렸거나 서랍이 열렸을 때만 보인다. DockManager만 만든다.
//
// 수명: UI 스레드 전용이다. 콜백은 이 요소가 사는 동안만 부른다. onPressed·onPinClicked 안에서 이
// 단추를 지우면 안 된다.
class DockSidebarButton final : public Element {
    ROCKS_UI_ELEMENT(DockSidebarButton, Element)

public:
    struct Args {
        // 오른쪽 사이드바의 단추인지다.
        bool rightSide = false;
        Text text;
        // 이름 위에 그리는 탭 아이콘이다(빈 키면 자리도 두지 않는다).
        VectorImageKey icon{};
        // 왼쪽 단추 누름이다(누르는 순간).
        Delegate<void()> onPressed;
        Delegate<void()> onPinClicked;
    };

    DockSidebarButton(Allocator& allocator, SharedPtr<TextShaper> shaper, DockTabLook look,
                      const DockTabStyle& style) noexcept;

    // 이름·고정 단추·툴팁을 만든다. 한 번만 부른다. 오류: 두 번째 AlreadyExists, 셰이퍼 없음
    // NotReady, 그 밖은 요소 만들기의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 이름 위 아이콘을 바꾼다. 빈 키면 아이콘과 그 자리를 없앤다. 오류는 요소 만들기의 것이다.
    Result<void> SetIcon(VectorImageKey icon) noexcept;
    // 이름과 툴팁의 글을 바꾼다. 오류는 글 묶기의 것이고, 그때는 앞의 이름을 둔다. Initialize
    // 전이면 NotReady다.
    Result<void> SetText(const Text& text) noexcept;
    // 서랍이 열렸는지, 고정했는지, 같은 쪽에 열린 서랍이 있는지를 바꾼다. 같은 쪽 서랍이 열리면 그
    // 쪽 단추의 이름이 모두 거꾸로 돈다(UE UpdateAppearance).
    void SetState(bool open, bool pinned, bool sideOpen) noexcept;
    // 접은 탭이 앱 전체에서 지금 쓰는 탭인지다(DockManager::IsCurrentTab).
    void SetCurrent(bool current) noexcept;
    bool IsDrawerOpen() const noexcept;
    bool IsPinned() const noexcept;
    const Element* PinButton() const noexcept;
    const TextLabel* Label() const noexcept;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    // 폭은 탭의 최대 높이고, 길이는 내용이 바라는 길이다(실제 길이는 DockManager가 탭
    // 최대 폭 안에서 정한다).
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    ColorRef PaintForegroundColor(bool disabled) const noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> MakePinButton(Delegate<void()>&& onClicked) noexcept;
    // 고정 단추의 그림·툴팁·보임을 상태에 맞춘다.
    void UpdatePinButton() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    DockTabLook look_;
    DockTabStyle style_;
    Delegate<void()> onPressed_;
    SharedPtr<TextLabel> label_;
    SharedPtr<Frame> icon_;
    SharedPtr<Element> pinIcon_;
    SharedPtr<Button> pin_;
    uint32 hoverCount_ = 0;
    bool rightSide_ = false;
    bool open_ = false;
    bool pinned_ = false;
    bool sideOpen_ = false;
    bool current_ = false;
};

} // namespace rocks::ui
