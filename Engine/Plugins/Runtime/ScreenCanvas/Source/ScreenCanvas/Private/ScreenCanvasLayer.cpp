#include "ScreenCanvasLayer.h"

namespace rocks {

namespace {

template <class T>
bool IsSameRecord(Span<const T> a, Span<const T> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

bool IsSameZones(Span<const ui::ClipZone> a, Span<const ui::ClipZone> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index].topLeft == b[index].topLeft) || !(a[index].topRight == b[index].topRight) ||
            !(a[index].bottomLeft == b[index].bottomLeft) ||
            !(a[index].bottomRight == b[index].bottomRight)) {
            return false;
        }
    }

    return true;
}

} // namespace

ScreenCanvasLayer::ScreenCanvasLayer(Allocator& allocator) noexcept
    : Element(allocator), lists_{ui::PaintList(allocator), ui::PaintList(allocator)} {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

ui::PaintList& ScreenCanvasLayer::Next() noexcept {
    return lists_[1 - shown_];
}

void ScreenCanvasLayer::Finish() noexcept {
    const ui::PaintList& next = Next();
    const ui::PaintList& shown = Shown();
    const bool same = IsSameRecord(next.Boxes(), shown.Boxes()) &&
                      IsSameRecord(next.Points(), shown.Points()) &&
                      IsSameZones(next.ClipZones(), shown.ClipZones());
    if (!same) {
        shown_ = 1 - shown_;
        InvalidatePaint();
    }
}

void ScreenCanvasLayer::Clear() noexcept {
    if (!Shown().Boxes().IsEmpty()) {
        lists_[shown_].Clear();
        InvalidatePaint();
    }
}

Vec2 ScreenCanvasLayer::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> ScreenCanvasLayer::OnPaint(ui::PaintList& list, int32) const noexcept {
    const ui::PaintList& shown = Shown();
    return shown.Boxes().IsEmpty() ? Result<void>::Success()
                                   : list.TryAppendRecorded(shown.Boxes(), shown.Pools());
}

} // namespace rocks
