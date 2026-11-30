#pragma once

#include "BrowserColumns.h"

#include <UiFramework/Layout/Frame.h>

namespace rocks::ui::gallery::content_browser {

class BrowserSplitter final : public Frame {
public:
    BrowserSplitter(Allocator& allocator, bool source) noexcept
        : Frame(allocator), source_(source) {
        SetCursorOverride(input::MouseCursor::ResizeHorizontal);
        PaintHandle();
    }

    void OnMouseEnter(uint32) noexcept override {
        hovered_ = true;
        PaintHandle();
    }

    void OnMouseLeave(uint32) noexcept override {
        hovered_ = false;
        PaintHandle();
    }

    void OnPointerCaptureLost(PointerSource, uint32, uint32) noexcept override {
        dragging_ = false;
        PaintHandle();
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.source != PointerSource::Mouse || !Parent()) {
            return {};
        }

        auto& columns = static_cast<BrowserColumns&>(*Parent());
        AffineTransform2D inverse;
        if (!columns.GetGeometry().render.TryInverse(inverse)) {
            return {};
        }

        const float x = inverse.Apply(event.position).x;
        if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
            start_ = x;
            width_ = columns.Width(source_);
            dragging_ = true;
            PaintHandle();
            return {.handled = true, .capture = true};
        }

        if (!dragging_) {
            return {};
        }

        if (event.type == PointerEventType::Move) {
            columns.Resize(source_, width_ + x - start_);
            return {.handled = true};
        }

        if (event.type == PointerEventType::Cancel ||
            (event.type == PointerEventType::Up && event.button == input::MouseButton::Left)) {
            dragging_ = false;
            PaintHandle();
            return {.handled = true, .releaseCapture = true};
        }

        return {};
    }

private:
    void PaintHandle() noexcept {
        (void)SetStyleBrush(StyleBrush::Color(dragging_  ? ThemeSlot::Primary
                                              : hovered_ ? ThemeSlot::Hover
                                                         : ThemeSlot::Recessed));
    }

    bool source_;
    bool hovered_ = false;
    bool dragging_ = false;
    float start_ = 0;
    float width_ = 0;
};

} // namespace rocks::ui::gallery::content_browser
