#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

// 필터 막대의 칩이다(UE SFilter·SFilterCheckBox — Docs/Design/UiToolkit 41.1절). 칩은 요청만 내고
// 상태는 막대가 정한다(SetFilterEnabled).
// - 누름(마우스·Enter·Space)은 Toggle, Ctrl+누름은 EnableAll, Alt+누름은 DisableAll, 두 번 누름은
//   EnableOnly, 가운데 단추는 Remove다(UE FilterCtrlClicked·AltClicked·DoubleClicked·
//   MiddleButtonClicked).
// - 오른쪽 단추를 놓거나 Shift+F10이면 문맥 메뉴 요청(칩 로컬 지점·사용자)이다.
// - 접근성은 체크 상자(켜짐이 Checked)다.
class FilterChip final : public Button {
    ROCKS_UI_ELEMENT(FilterChip, Button)

public:
    enum class Request : uint8 {
        Toggle,
        EnableAll,
        DisableAll,
        EnableOnly,
        Remove
    };
    using RequestHandler = Delegate<void(Request)>;
    // (칩 로컬 지점, 사용자, 연 입력 — 오른쪽 단추면 Pointer, Shift+F10이면 Navigation)이다.
    using ContextRequest = Delegate<void(Vec2, uint32, FocusCause)>;

    explicit FilterChip(Allocator& allocator) noexcept;
    void SetOnRequest(RequestHandler&& handler) noexcept;
    void SetOnContextRequest(ContextRequest&& request) noexcept;
    void SetFilterEnabled(bool enabled) noexcept;
    bool IsFilterEnabled() const noexcept;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    void Send(Request request) noexcept;

    RequestHandler request_;
    ContextRequest context_;
    bool enabled_ = false;
    // 마지막 왼쪽 Down의 연속 횟수다(두 번째 누름의 활성화가 EnableOnly — 키 활성화 뒤 1).
    uint8 pressClicks_ = 1;
};

} // namespace rocks::ui
