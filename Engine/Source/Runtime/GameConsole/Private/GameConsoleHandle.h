#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::detail {

// 콘솔 창의 아래 테두리다(Docs/Design/GameConsole.ko.md 4.1절). 왼쪽 단추나 손가락으로 끌면 창
// 높이를 바꾼다.
//
// 사용 예:
//   auto handle = SharedPtr<GameConsoleHandle>::TryMake(allocator, allocator);
//   REQUIRE(handle.Value()->Initialize(onDragged, onFinished));
class ROCKS_GAMECONSOLE_API GameConsoleHandle final : public ui::Frame {
    ROCKS_UI_ELEMENT(GameConsoleHandle, ui::Frame)

public:
    // 테두리의 두께다(배율 1의 픽셀).
    static constexpr float Thickness = 6.0f;

    explicit GameConsoleHandle(Allocator& allocator) noexcept;

    // onDragged는 끄는 동안 테두리의 아래 끝이 있어야 할 화면 자리를 받는다. onFinished는 놓거나
    // 끌기가 끊겼을 때다. 오류: brush 할당 실패.
    Result<void> Initialize(Delegate<void(Vec2)> onDragged, Delegate<void()> onFinished) noexcept;

    bool IsDragging() const noexcept {
        return dragging_;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    bool IsDraggedBy(ui::PointerSource source, uint32 userId, uint32 pointerId) const noexcept;
    void EndDrag() noexcept;
    // 올렸거나 끄는 중이면 밝은 색이다.
    void UpdateBrush() noexcept;

    Delegate<void(Vec2)> onDragged_;
    Delegate<void()> onFinished_;
    // 누른 자리에서 테두리 아래 끝까지다(창 좌표).
    Vec2 grabOffset_{};
    ui::PointerSource source_ = ui::PointerSource::Mouse;
    uint32 user_ = 0;
    uint32 pointer_ = 0;
    bool dragging_ = false;
    bool hovered_ = false;
};

} // namespace rocks::detail
