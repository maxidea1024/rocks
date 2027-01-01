#include "GameConsoleHandle.h"

#include "GameConsoleLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::detail {

GameConsoleHandle::GameConsoleHandle(Allocator& allocator) noexcept : Frame(allocator) {
    SetDesiredSize(Vec2(0.0f, Thickness));
}

Result<void> GameConsoleHandle::Initialize(Delegate<void(Vec2)> onDragged,
                                           Delegate<void()> onFinished) noexcept {
    onDragged_ = Move(onDragged);
    onFinished_ = Move(onFinished);
    return SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Header));
}

bool GameConsoleHandle::IsDraggedBy(ui::PointerSource source, uint32 userId,
                                    uint32 pointerId) const noexcept {
    return dragging_ && source == source_ && userId == user_ && pointerId == pointer_;
}

ui::PointerReply GameConsoleHandle::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    switch (event.type) {
    case ui::PointerEventType::Down: {
        const bool isPrimary =
            event.source == ui::PointerSource::Touch || event.button == input::MouseButton::Left;
        if (!isPrimary || dragging_) {
            break;
        }

        const ui::Geometry& geometry = GetGeometry();
        grabOffset_ = geometry.render.Apply(Vec2(0.0f, geometry.size.y)) - event.position;
        source_ = event.source;
        user_ = event.userId;
        pointer_ = event.pointerId;
        dragging_ = true;
        UpdateBrush();
        return {.handled = true, .capture = true};
    }
    case ui::PointerEventType::Move:
        if (IsDraggedBy(event.source, event.userId, event.pointerId)) {
            onDragged_.ExecuteIfBound(event.position + grabOffset_);
            return {.handled = true};
        }
        break;
    case ui::PointerEventType::Up:
    case ui::PointerEventType::Cancel:
        if (IsDraggedBy(event.source, event.userId, event.pointerId)) {
            EndDrag();
            return {.handled = true, .releaseCapture = true};
        }
        break;
    default:
        break;
    }

    return Frame::OnPointerEvent(event);
}

void GameConsoleHandle::OnPointerCaptureLost(ui::PointerSource source, uint32 userId,
                                             uint32 pointerId) noexcept {
    if (IsDraggedBy(source, userId, pointerId)) {
        EndDrag();
    }

    Frame::OnPointerCaptureLost(source, userId, pointerId);
}

void GameConsoleHandle::OnMouseEnter(uint32 user) noexcept {
    hovered_ = true;
    UpdateBrush();
    Frame::OnMouseEnter(user);
}

void GameConsoleHandle::OnMouseLeave(uint32 user) noexcept {
    hovered_ = false;
    UpdateBrush();
    Frame::OnMouseLeave(user);
}

input::MouseCursor GameConsoleHandle::QueryMouseCursor(Vec2) const noexcept {
    return input::MouseCursor::ResizeVertical;
}

void GameConsoleHandle::EndDrag() noexcept {
    dragging_ = false;
    UpdateBrush();
    onFinished_.ExecuteIfBound();
}

void GameConsoleHandle::UpdateBrush() noexcept {
    const ui::ThemeSlot slot =
        hovered_ || dragging_ ? ui::ThemeSlot::Hover2 : ui::ThemeSlot::Header;
    if (auto set = SetStyleBrush(ui::StyleBrush::Color(slot)); !set) {
        Log::Warning(LogGameConsole, "The console border could not change its color: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::detail
