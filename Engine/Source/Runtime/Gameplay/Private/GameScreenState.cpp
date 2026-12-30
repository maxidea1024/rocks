#include <Gameplay/GameScreenState.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

void GameScreenState::TrackMouse(Span<const input::InputEvent> events) noexcept {
    for (const input::InputEvent& event : events) {
        bool placed = false;
        switch (event.type) {
        case input::InputEventType::MouseMove:
            // 커서를 잠근 동안의 이동은 잠근 자리를 싣고 온다.
            placed = true;
            break;
        case input::InputEventType::MouseDown:
        case input::InputEventType::MouseUp:
        case input::InputEventType::MouseWheel:
            placed = event.hasPointerPosition;
            break;
        case input::InputEventType::MouseLeave:
            mousePosition = {};
            break;
        default:
            break;
        }

        if (placed && math::IsFinite(event.x) && math::IsFinite(event.y)) {
            mousePosition = Vec2(event.x, event.y);
        }
    }
}

} // namespace rocks
