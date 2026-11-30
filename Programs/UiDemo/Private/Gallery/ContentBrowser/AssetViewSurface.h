#pragma once

#include <UiFramework/Layout/Frame.h>

namespace rocks::ui::gallery::content_browser {

class AssetViewSurface final : public Frame {
public:
    explicit AssetViewSurface(Allocator& allocator) noexcept : Frame(allocator) {
    }

    Delegate<void(Vec2, uint32)> contextClick;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.source != PointerSource::Mouse || event.button != input::MouseButton::Right) {
            return {};
        }

        if (event.type == PointerEventType::Down) {
            return {.handled = true, .capture = true};
        }

        if (event.type != PointerEventType::Up) {
            return {};
        }

        contextClick.ExecuteIfBound(event.position, event.userId);
        return {.handled = true, .releaseCapture = true};
    }
};

} // namespace rocks::ui::gallery::content_browser
