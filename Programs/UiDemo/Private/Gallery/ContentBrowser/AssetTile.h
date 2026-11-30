#pragma once

#include <UiFramework/Controls/Button.h>

namespace rocks::ui::gallery::content_browser {

class AssetTile final : public Button {
public:
    explicit AssetTile(Allocator& allocator) noexcept : Button(allocator) {
    }

    Delegate<void()> open, select;
    Delegate<void(Vec2, uint32)> contextClick;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.source == PointerSource::Mouse && event.button == input::MouseButton::Right) {
            if (event.type == PointerEventType::Down) {
                select.ExecuteIfBound();
                return {.handled = true, .capture = true};
            }

            if (event.type == PointerEventType::Up) {
                contextClick.ExecuteIfBound(event.position, event.userId);
                return {.handled = true, .releaseCapture = true};
            }
        }

        if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left &&
            event.clickCount == 2) {
            open.ExecuteIfBound();
            return {.handled = true};
        }

        return Button::OnPointerEvent(event);
    }

    void OnActivated() noexcept override {
        select.ExecuteIfBound();
    }
};

} // namespace rocks::ui::gallery::content_browser
