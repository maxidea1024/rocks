#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorArea.h>
#include <UiFramework/Colors/ColorPickerMath.h>

namespace rocks::ui {

ColorArea::ColorArea(Allocator& allocator) noexcept
    : Element(allocator), style_(DefaultColorPickerStyle()) {
}

Result<void> ColorArea::SetSelectedColor(LinearColor hsv) noexcept {
    if (!hsv.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(hsv == selected_)) {
        selected_ = hsv;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

LinearColor ColorArea::SelectedColor() const noexcept {
    return selected_;
}

void ColorArea::SetShowSelector(bool show) noexcept {
    showSelector_ = show;
    InvalidatePaint();
}

void ColorArea::SetColorPickerStyle(const ColorPickerStyle& style) noexcept {
    styleExplicit_ = true;
    style_ = style;
    InvalidatePaint();
}

void ColorArea::ApplyStyles(const UiHostServices& host) noexcept {
    if (styleExplicit_) {
        return;
    }

    const ColorPickerStyle* style = host.FindStyle<ColorPickerStyle>("ColorPicker");
    const ColorPickerStyle& next = style ? *style : DefaultColorPickerStyle();
    if (!(next == style_)) {
        style_ = next;
        InvalidatePaint();
    }
}

const ColorPickerStyle& ColorArea::Style() const noexcept {
    return style_;
}

void ColorArea::SetOnValueChanged(Delegate<void(LinearColor)>&& callback) noexcept {
    changed_ = Move(callback);
}

void ColorArea::SetOnDragBegin(Delegate<void()>&& callback) noexcept {
    beginDrag_ = Move(callback);
}

void ColorArea::SetOnDragEnd(Delegate<void()>&& callback) noexcept {
    endDrag_ = Move(callback);
}

bool ColorArea::IsDragging() const noexcept {
    return dragging_;
}

uint32 ColorArea::RegionCount() const noexcept {
    return 1;
}

void ColorArea::ChangeSelected(LinearColor hsv) noexcept {
    if (hsv == selected_ || !hsv.IsFinite()) {
        return;
    }

    selected_ = hsv;
    InvalidatePaint();
    changed_.ExecuteIfBound(hsv);
}

bool ColorArea::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply ColorArea::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown || dragging_) {
        return Element::OnKeyEvent(key);
    }

    const float scale = key.chord.shift     ? ColorAreaShiftScale
                        : key.chord.control ? PickerCtrlScale
                                            : 1.0f;
    const Optional<LinearColor> next = StepByKey(key.input.key, scale);
    if (!next) {
        return Element::OnKeyEvent(key);
    }

    // 방향키는 초점 이동보다 먼저 먹는다(Tab으로 빠져나간다 — 25.4절).
    ChangeSelected(next.Value());
    return KeyReply::Handled();
}

PointerReply ColorArea::OnPointerEvent(const PointerEvent& event) noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    if (dragging_ &&
        (event.source != source_ || event.userId != user_ || event.pointerId != pointer_)) {
        return {};
    }

    const bool mouse = event.source == PointerSource::Mouse;
    if (event.type == PointerEventType::Down) {
        if (dragging_ || (mouse && event.button != input::MouseButton::Left)) {
            return {};
        }

        const Vec2 local = inverse.Apply(event.position);
        const Optional<uint32> region = RegionAt(local);
        if (!region) {
            return {};
        }

        // 누름: 그 자리 값, 끌기 시작, capture·초점·커서 잠금(UE 48–77행 — Rocks는 늘 잠근다).
        dragging_ = true;
        dragRegion_ = region.Value();
        dragPoint_ = ClampToRegion(dragRegion_, local);
        source_ = event.source;
        user_ = event.userId;
        pointer_ = event.pointerId;
        beginDrag_.ExecuteIfBound();
        ChangeSelected(ColorAt(dragRegion_, dragPoint_));
        if (Application* app = Application::Find(*this)) {
            const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this)
                                            : app->GetRoot().Get() == this ? app->GetRoot()
                                                                           : SharedPtr<Element>{};
            if (self) {
                (void)app->SetFocus(event.userId, self, FocusCause::Pointer);
            }
        }

        return {.handled = true, .capture = true, .lockCursor = mouse};
    }

    if (!dragging_) {
        return {};
    }

    if (event.type == PointerEventType::Move) {
        // 상대 이동 × 배율(Ctrl × 0.1)로 선택 점을 옮기고 구역으로 자른다(UE 198–223행). 이동량은
        // 창 좌표라 로컬로 바꾼다.
        Vec2 moved{};
        if (event.hasDelta) {
            moved = inverse.Apply(event.position + event.delta) - inverse.Apply(event.position);
        } else {
            moved = inverse.Apply(event.position) - dragPoint_;
        }

        Application* app = Application::Find(*this);
        const bool fine = app && app->IsControlDown(event.userId);
        const float scale = DragScale(dragRegion_) * (fine ? PickerCtrlScale : 1.0f);
        if (event.hasDelta) {
            dragPoint_ = ClampToRegion(dragRegion_, dragPoint_ + moved * scale);
        } else {
            // 잠그지 않은 끌기(터치·펜)는 손가락 자리를 따른다.
            dragPoint_ = ClampToRegion(dragRegion_, inverse.Apply(event.position));
        }

        ChangeSelected(ColorAt(dragRegion_, dragPoint_));
        return {.handled = true};
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        PointerReply reply{.handled = true, .releaseCapture = true};
        // 커서는 선택자 자리로 둔다(UE SetMousePos).
        if (const Optional<Vec2> point = SelectorPoint(dragRegion_)) {
            reply.releaseCursorAt = GetGeometry().render.Apply(point.Value());
        }

        EndDrag();
        return reply;
    }

    return {.handled = true};
}

void ColorArea::EndDrag() noexcept {
    if (!dragging_) {
        return;
    }

    dragging_ = false;
    InvalidatePaint();
    endDrag_.ExecuteIfBound();
}

void ColorArea::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (dragging_ && source == source_ && user == user_ && pointer == pointer_) {
        EndDrag();
    }
}

Result<void> ColorArea::OnPaint(PaintList& list, int32 layer) const noexcept {
    auto painted = PaintArea(list, layer);
    if (!painted || !showSelector_ || style_.selector.mode == BrushMode::None) {
        return painted;
    }

    const Vec2 size = style_.selectorSize;
    const StyleColorContext context = list.ColorContext();
    for (uint32 region = 0; region < RegionCount(); ++region) {
        const Optional<Vec2> point = SelectorPoint(region);
        if (!point) {
            continue;
        }

        const Vec2 origin = point.Value() - size * 0.5f;
        auto added = list.TryAddBrush(
            GetGeometry().MakeChild(size, {1, 0, 0, 1, origin.x, origin.y}, {}, {}),
            style_.selector.Resolve(list.Theme(), context), {1, 1, 1, 1}, layer);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
