#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Window/WindowAppIcon.h>
#include <UiFramework/Window/WindowControlButton.h>

namespace rocks::ui {

class UiTimer;

// 제목 막대 반짝임 값이다(UE SWindowTitleBarDefs — SWindowTitleBar.h 32–36행, Docs/Design/UiToolkit
// 39.1절): 초당 반짝임 수, 길이(초), 덮는 흰색의 최대 불투명도 배율(SWindowTitleBar.cpp 616행).
inline constexpr float WindowFlashFrequency = 5.5f;
inline constexpr float WindowFlashDuration = 1.0f;
inline constexpr float WindowFlashAreaOpacity = 0.4f;

// 직접 그린 창의 제목 막대다(UE SWindowTitleBar — SWindowTitleBar.cpp 186–360행, Docs/Design/
// UiToolkit 9.1절 UW7b). 왼쪽에 앱 아이콘(누르면 시스템 메뉴)과 왼쪽 내용(주 메뉴 막대 자리),
// 가운데에 제목, 오른쪽 위에 최소화·최대화(복원)·닫기를 둔다. 막대의 빈 곳은 창 영역 Caption이라
// 끌면 창이 옮겨지고 더블클릭하면 최대화가 바뀐다(OS 처리). 제목은 막대 전체 폭의 가운데에 두고,
// 왼쪽 내용·버튼과 겹치면 그 사이로 줄인다.
//
// 사용 예:
//   auto bar = SharedPtr<WindowTitleBar>::TryMake(allocator, allocator);
//   bar.Value()->Construct({.title = shapedTitle,
//                           .onMinimize = ..., .onToggleMaximize = ..., .onClose = ...});
class ROCKS_UIFRAMEWORK_API WindowTitleBar final : public Element {
    ROCKS_UI_ELEMENT(WindowTitleBar, Element)

public:
    struct Args {
        // 호출자가 style.title.font로 shaping한 제목이다. 없으면 제목을 비운다.
        SharedPtr<TextLabel> title{};
        // 앱 아이콘 오른쪽에 둘 내용이다(주 메뉴 막대 — UW7c).
        SharedPtr<Element> leftContent{};
        bool showAppIcon = true;
        // 큰 앱 아이콘을 쓴다(UE SWindowTitleBar::SetAllowMenuBar). 아이콘은 막대 아래 줄까지
        // 내려가므로 막대가 아니라 WindowChrome이 내용 위에 놓는다. 내용의 첫 줄은 왼쪽
        // WindowLargeIconTabInset을 비워야 한다.
        bool largeAppIcon = false;
        // 창이 최소화·최대화를 허용하는지다(UE HasMinimizeBox·HasMaximizeBox). 아니면 버튼을 끈다.
        bool canMinimize = true;
        bool canMaximize = true;
        // 창 버튼 툴팁 레이블을 만든다("Minimize"·"Maximize"/"Restore Down"·"Close" — UE
        // SWindowTitleBar.cpp 149·165·181행). 레이블을 묶어야 언어 전환을 따른다(보통
        // MakeStyledLabel — Docs/Design/Localization 9.2b절 LZ2b5). 비우면 툴팁이 없다.
        Delegate<Result<SharedPtr<TextLabel>>(const Text&, const FontStyle&)> makeLabel{};
        Delegate<void()> onMinimize{};
        Delegate<void()> onToggleMaximize{};
        Delegate<void()> onClose{};
        // 전체 화면에서 제목 줄을 두 번 누르면 부른다(UE SWindowTitleBarArea
        // RequestToggleFullscreen — 호출자가 창 모드로 돌린다). 비우면 두 번 누르기를 무시한다.
        Delegate<void()> onToggleFullscreen{};
    };

    explicit WindowTitleBar(Allocator& allocator,
                            const WindowStyle& style = DefaultWindowStyle()) noexcept;
    Result<void> Construct(Args&& args) noexcept;

    // 창이 최대화되어 있으면 최대화 버튼을 복원 모양으로 바꾼다.
    void SetMaximized(bool maximized) noexcept;
    // 전체 화면이면 최대화 버튼을 "전체 화면 나가기"로 바꾼다(누르면 onToggleMaximize — 호출자가
    // 전체 화면을 끈다). 전체 화면에서 막대는 Client로 답하고(끌어 옮기지 않음) 두 번 누르기를
    // onToggleFullscreen으로 받는다(Docs/Design/UiToolkit 19.2절).
    void SetFullscreen(bool fullscreen) noexcept;
    // 비활성 창은 제목과 앱 아이콘을 흐리게 그린다(InactiveWindowTitleOpacity).
    void SetActive(bool active) noexcept;
    // 제목 막대를 WindowFlashDuration 동안 반짝인다(UE SWindowTitleBar::Flash — 39.1절). 제목
    // 영역에 흰색(알파 = 값 × WindowFlashAreaOpacity)을 덮고, 창 버튼 아이콘·앱 아이콘에 흰색 →
    // 검정을 값만큼 곱한다(UE GetWindowTitleContentColor — 제목 글자와 버튼 판 바탕은 그대로).
    // 반짝이는 중이면 처음부터 다시 한다. 트리 밖이거나 Application이 없으면 NotReady, 타이머 할당
    // 실패는 그 오류다. 반짝이는 도중 트리에서 떨어지면 프레임 타이머가 멈춰 그 자리에
    // 머물다가 다시 붙으면 이어서 끝난다(떨어진 동안은 그려지지 않는다).
    Result<void> Flash() noexcept;
    bool IsFlashing() const noexcept;
    // 지금 반짝임 값(0–1)이다.
    float FlashValue() const noexcept;
    // 진행 t(0–1 — 길이로 나눈 경과)의 반짝임 값이다: 0.5(sin(2π·길이·빈도·t) + 1)·(1 − t). 범위
    // 밖이면 0이다.
    static float FlashCurve(float t) noexcept;
    bool IsActive() const noexcept;
    // 제목을 바꾼다(창 제목이 바뀔 때 — UE SWindowTitleBar는 창 GetTitle에 묶인다). 비우면 제목이
    // 없다.
    Result<void> SetTitle(SharedPtr<TextLabel> title) noexcept;

    // 제목 높이 titleHeight일 때 막대의 높이다(떠 있는 창의 크기를 내용 크기에서 정할 때 — UE
    // SWindow::GetWindowSizeFromClientSize).
    static float DesiredHeight(const WindowStyle& style, float titleHeight) noexcept;
    const SharedPtr<WindowControlButton>& ControlButton(WindowButtonRole role) const noexcept;

    // 막대 밖(내용 위)에 놓아야 하는 큰 앱 아이콘이다(작은 아이콘이거나 없으면 null).
    SharedPtr<WindowAppIcon> LargeAppIcon() const noexcept {
        return largeIcon_ ? icon_ : SharedPtr<WindowAppIcon>{};
    }

    input::WindowRegion GetWindowRegion() const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    // 반짝임 한 프레임이다(경과를 더하고 값·아이콘 색을 맞춘다).
    void StepFlash(double delta) noexcept;
    // 창 버튼·앱 아이콘 곱하기 색을 반짝임 값에 맞춘다(0이면 흰색).
    void ApplyFlashTint() noexcept;
    Result<void> AttachToolTip(WindowControlButton& button, WindowButtonRole role) noexcept;

    Allocator& allocator_;
    WindowStyle style_;
    SharedPtr<WindowAppIcon> icon_;
    bool largeIcon_ = false;
    SharedPtr<Element> left_;
    SharedPtr<TextLabel> title_;
    SharedPtr<WindowControlButton> buttons_[3];
    Delegate<Result<SharedPtr<TextLabel>>(const Text&, const FontStyle&)> makeLabel_;
    Delegate<void()> toggleFullscreen_;
    bool active_ = true;
    bool fullscreen_ = false;
    SharedPtr<UiTimer> flashTimer_;
    double flashElapsed_ = 0;
    float flash_ = 0;
};

} // namespace rocks::ui
