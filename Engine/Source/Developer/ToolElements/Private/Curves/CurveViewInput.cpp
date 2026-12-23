#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveInput{"ToolElements.Curves"};
// 휠 한 칸의 확대 비율과 한 번에 바뀌는 한도다(UE).
constexpr double CurveWheelZoom = 0.1;
constexpr double CurveWheelZoomLimit = 0.9;
// 끌어서 확대할 때 처음 범위의 이 비율보다 좁아지지 않는다.
constexpr double CurveDragZoomMinimum = 1.0e-3;

constexpr TextLiteral CurveMoveKeysText = Loc("ToolElements.CurveView.MoveKeys", "Move Keys",
                                              {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveAddKeyText =
    Loc("ToolElements.CurveView.AddKey", "Add Key", {.note = "Undo entry of the curve editor."});

float DistanceToSegment(Vec2 point, Vec2 from, Vec2 to) noexcept {
    const Vec2 along = to - from;
    const float length = along.x * along.x + along.y * along.y;
    const Vec2 offset = point - from;
    const float at =
        length > 0 ? math::Clamp((offset.x * along.x + offset.y * along.y) / length, 0.0f, 1.0f)
                   : 0.0f;
    const Vec2 gap = offset - along * at;
    return math::Sqrt(gap.x * gap.x + gap.y * gap.y);
}

} // namespace

Optional<Vec2> CurveView::Local(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(position);
}

CurveHit CurveView::HitTest(Vec2 position) const noexcept {
    const Optional<Vec2> local = Local(position);
    return local ? HitTestLocal(*local) : CurveHit{};
}

CurveHit CurveView::HitTestLocal(Vec2 local) const noexcept {
    const Vec2 size = GetGeometry().size;
    if (!space_.IsValid() || local.x < 0 || local.y < 0 || local.x > size.x || local.y > size.y) {
        return {};
    }

    // 키가 먼저다. 거리가 같으면 위에 그린 것(뒤의 곡선)이다.
    CurveHit hit;
    const float reach = icons::CurveKeySize.x * 0.5f + CurveKeyHitMargin;
    float nearest = reach * 2;
    for (const auto& track : tracks_) {
        const CurveSpace& space = SpaceOf(*track);
        const double end = space.TimeAt(static_cast<double>(local.x + reach));
        for (usize i = track->FirstKeyFrom(space.TimeAt(static_cast<double>(local.x - reach)));
             i < track->keys.Size() && track->keys[i].time <= end; ++i) {
            const Vec2 gap = space.ToPixel(track->keys[i].time, track->keys[i].value) - local;
            const float distance = math::Sqrt(gap.x * gap.x + gap.y * gap.y);
            if (math::Abs(gap.y) <= reach && distance <= nearest) {
                nearest = distance;
                hit = {track->id, track->keys[i].handle};
            }
        }
    }

    if (hit.IsKey()) {
        return hit;
    }

    nearest = CurveHoverDistance;
    for (const auto& track : tracks_) {
        const Span<const Vec2> points = track->points.View();
        // 점은 x가 줄지 않는다. 손이 닿는 x의 앞 점부터 본다.
        usize low = 0;
        usize high = points.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (points[middle].x < local.x - CurveHoverDistance) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        for (usize i = math::Max(low, usize{1});
             i < points.Size() && points[i - 1].x <= local.x + CurveHoverDistance; ++i) {
            const float distance = DistanceToSegment(local, points[i - 1], points[i]);
            if (distance <= nearest) {
                nearest = distance;
                hit = {track->id, {}};
            }
        }
    }

    return hit;
}

bool CurveView::ShiftDown(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    return app && app->IsShiftDown(user);
}

CurveSelectMode CurveView::ModeFor(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    if (!app) {
        return CurveSelectMode::Replace;
    }

    return app->IsShiftDown(user)     ? CurveSelectMode::Add
           : app->IsAltDown(user)     ? CurveSelectMode::Remove
           : app->IsControlDown(user) ? CurveSelectMode::Toggle
                                      : CurveSelectMode::Replace;
}

void CurveView::SetHovered(const CurveHit& hit) noexcept {
    if (hit == hovered_) {
        return;
    }

    hovered_ = hit;
    InvalidatePaint();
    // 툴팁을 다시 달아 열린 툴팁을 새 곡선으로 바꾼다.
    if (auto reset = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !reset) {
        Log::Warning(LogCurveInput, "The curve tooltip could not be updated: {Error}",
                     ErrorCodeName(reset.Error()));
    }
}

PointerReply CurveView::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = Local(event.position);
    if (!initialized_ || !local || !space_.IsValid()) {
        return Element::OnPointerEvent(event);
    }

    switch (event.type) {
    case PointerEventType::Wheel: {
        if (event.wheel == 0) {
            break;
        }

        const double factor = 1.0 - math::Clamp(CurveWheelZoom * static_cast<double>(event.wheel),
                                                -CurveWheelZoomLimit, CurveWheelZoomLimit);
        space_.ZoomAround(*local, factor, factor);
        viewSet_ = true;
        ViewChanged();
        return {.handled = true};
    }
    case PointerEventType::Down:
        return OnPress(event, *local);
    case PointerEventType::Move:
        return OnMove(event, *local);
    case PointerEventType::Up:
        return OnRelease(event, *local);
    case PointerEventType::Cancel:
        CancelGesture();
        break;
    }

    return Element::OnPointerEvent(event);
}

PointerReply CurveView::OnPress(const PointerEvent& event, Vec2 local) noexcept {
    // 이미 누르고 있으면 다른 단추는 무시한다.
    if (gesture_ != Gesture::None) {
        return {.handled = true};
    }

    SyncAll();
    button_ = event.button;
    pressAt_ = local;
    dragAt_ = local;
    lock_ = AxisLock::None;
    pressTime_ = space_.TimeAt(static_cast<double>(local.x));
    pressValue_ = space_.ValueAt(static_cast<double>(local.y));
    switch (event.button) {
    case input::MouseButton::Left: {
        const CurveHit hit = HitTestLocal(local);
        if (!hit.IsKey()) {
            gesture_ = Gesture::PressEmpty;
            break;
        }

        gesture_ = Gesture::PressKey;
        const CurveKeyRef ref{hit.curve, hit.key};
        const CurveSelectMode mode = ModeFor(event.userId);
        // 이미 고른 키를 그냥 누르면 선택을 그대로 두고 함께 끈다.
        if (mode == CurveSelectMode::Replace && selection_.Contains(ref)) {
            break;
        }

        if (auto selected = Select(ref, mode); !selected) {
            Log::Warning(LogCurveInput, "A curve key could not be selected: {Error}",
                         ErrorCodeName(selected.Error()));
        }

        break;
    }
    case input::MouseButton::Middle:
        PressMiddle(event, local);
        break;
    case input::MouseButton::Right: {
        const Application* app = Application::Find(*this);
        const bool zoom = app && app->IsAltDown(event.userId);
        gesture_ = zoom ? Gesture::PressZoom : Gesture::PressPan;
        zoomStart_ = space_;
        break;
    }
    default:
        return Element::OnPointerEvent(event);
    }

    SetHovered({});
    return {.handled = true, .capture = true};
}

void CurveView::PressMiddle(const PointerEvent& event, Vec2 local) noexcept {
    gesture_ = Gesture::PressMiddle;
    const CurveHit hit = HitTestLocal(local);
    Track* track = FindTrack(hit.curve);
    if (hit.IsKey()) {
        // 이미 키가 있는 자리다. 그 키를 끈다.
        if (!selection_.Contains({hit.curve, hit.key})) {
            (void)Select({hit.curve, hit.key}, CurveSelectMode::Replace);
        }

        return;
    }

    // Shift는 고른 키를 옮기겠다는 뜻이다(UE).
    if (track == nullptr || track->source->IsReadOnly() ||
        (ShiftDown(event.userId) && !selection_.IsEmpty())) {
        return;
    }

    const CurveSpace& space = SpaceOf(*track);
    const double time = CurveSnap::Apply(space.TimeAt(static_cast<double>(local.x)), snap_.time);
    if (const usize taken = track->FindKeyAt(time); taken != track->keys.Size()) {
        (void)Select({track->id, track->keys[taken].handle}, CurveSelectMode::Replace);
        return;
    }

    // 평평한 곡선은 평평하게 둔다(UE).
    const Optional<Interval<double>> range = track->source->ValueRange();
    const bool flat = range && range->Size() == 0;
    const double value =
        flat ? range->min
             : CurveSnap::Apply(space.ValueAt(static_cast<double>(local.y)), snap_.value);
    const Application* app = Application::Find(*this);
    const bool keepShape = app && app->IsControlDown(event.userId);
    BeginEdit(CurveAddKeyText);
    auto added = insertion_->Insert(*track->source, track->keys.View(), time, value, keepShape);
    if (!added) {
        EndEdit(false);
        Log::Warning(LogCurveInput, "A curve key could not be added: {Error}",
                     ErrorCodeName(added.Error()));
        return;
    }

    const CurveId curve = track->id;
    SyncAll();
    (void)Select({curve, added.Value()}, CurveSelectMode::Replace);
}

PointerReply CurveView::OnMove(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None) {
        hoverAt_ = local;
        SetHovered(HitTestLocal(local));
        return Element::OnPointerEvent(event);
    }

    const Vec2 previous = dragAt_;
    const Vec2 total = local - pressAt_;
    if (total.x * total.x + total.y * total.y >= PointerDragThreshold * PointerDragThreshold) {
        StartDrag();
    }

    switch (gesture_) {
    case Gesture::MoveKeys:
        dragAt_ = local;
        UpdateKeyDrag(event.userId, CurveChange::Interactive);
        break;
    case Gesture::Marquee:
        dragAt_ = local;
        InvalidatePaint();
        break;
    case Gesture::Pan:
        dragAt_ = local;
        space_.Pan(local - previous);
        viewSet_ = true;
        ViewChanged();
        break;
    case Gesture::Zoom: {
        dragAt_ = local;
        // 처음 범위에서 끈 거리만큼 좁히거나 넓힌다(UE — 오른쪽으로 끌면 확대).
        const Vec2 size = space_.Size();
        const double time =
            math::Max(1.0 - static_cast<double>(total.x / size.x), CurveDragZoomMinimum);
        const double value =
            math::Max(1.0 + static_cast<double>(total.y / size.y), CurveDragZoomMinimum);
        space_ = zoomStart_;
        space_.ZoomAround(pressAt_, time, ShiftDown(event.userId) ? value : time);
        viewSet_ = true;
        ViewChanged();
        break;
    }
    default:
        break;
    }

    return {.handled = true};
}

void CurveView::StartDrag() noexcept {
    switch (gesture_) {
    case Gesture::PressEmpty:
        gesture_ = Gesture::Marquee;
        break;
    case Gesture::PressPan:
        gesture_ = Gesture::Pan;
        break;
    case Gesture::PressZoom:
        gesture_ = Gesture::Zoom;
        break;
    case Gesture::PressKey:
    case Gesture::PressMiddle:
        if (!BeginKeyDrag()) {
            break;
        }

        // 가운데로 넣은 키는 넣을 때 연 묶음을 이어 쓴다.
        if (!editing_) {
            BeginEdit(CurveMoveKeysText);
        }

        gesture_ = Gesture::MoveKeys;
        break;
    default:
        break;
    }
}

bool CurveView::BeginKeyDrag() noexcept {
    SyncAll();
    drag_->Clear();
    Array<CurveKeyView> keys(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly()) {
            continue;
        }

        keys.Clear();
        Result<void> collected = Result<void>::Success();
        for (usize i = 0; collected && i < track->keys.Size(); ++i) {
            if (selection_.Contains({track->id, track->keys[i].handle})) {
                collected = keys.TryPushBack(track->keys[i]);
            }
        }

        if (collected) {
            collected = drag_->AddCurve(track->id, *track->source, keys.View());
        }

        if (!collected) {
            drag_->Clear();
            Log::Warning(LogCurveInput, "The selected curve keys could not be dragged: {Error}",
                         ErrorCodeName(collected.Error()));
            return false;
        }
    }

    return !drag_->IsEmpty();
}

void CurveView::UpdateKeyDrag(uint32 user, CurveChange change) noexcept {
    Vec2 to = dragAt_;
    if (!ShiftDown(user)) {
        lock_ = AxisLock::None;
    } else {
        if (lock_ == AxisLock::None) {
            const Vec2 moved = dragAt_ - pressAt_;
            lock_ = math::Abs(moved.x) >= math::Abs(moved.y) ? AxisLock::Time : AxisLock::Value;
        }

        (lock_ == AxisLock::Time ? to.y : to.x) = lock_ == AxisLock::Time ? pressAt_.y : pressAt_.x;
    }

    for (usize i = 0; i < drag_->CurveCount(); ++i) {
        const Track* track = FindTrack(drag_->CurveAt(i));
        if (track == nullptr) {
            continue;
        }

        // 끄는 동안 화면을 확대해도 누른 자리의 시간·값에서 잰다.
        const CurveSpace& space = SpaceOf(*track);
        const double time =
            lock_ == AxisLock::Value ? 0.0 : space.TimeAt(static_cast<double>(to.x)) - pressTime_;
        const double value =
            lock_ == AxisLock::Time ? 0.0 : space.ValueAt(static_cast<double>(to.y)) - pressValue_;
        if (auto moved = drag_->Move(i, time, value, snap_, change); !moved) {
            Log::Warning(LogCurveInput, "The dragged curve keys could not be moved: {Error}",
                         ErrorCodeName(moved.Error()));
        }
    }

    SyncAll();
}

void CurveView::EndKeyDrag(bool apply) noexcept {
    Result<void> ended = apply ? drag_->Finish() : Result<void>::Success();
    const bool applied = apply && ended;
    if (applied) {
        // 옮긴 자리는 확정됐다. 겹친 키를 못 지워도 편집은 남는다.
        ended = drag_->RemoveOverlapped();
        insertion_->Clear();
    } else {
        auto restored = drag_->Cancel();
        if (auto reverted = insertion_->Revert(); restored && !reverted) {
            restored = Move(reverted);
        }

        ended = ended ? Move(restored) : Move(ended);
    }

    if (!ended) {
        Log::Error(LogCurveInput, "The curve key drag could not be finished: {Error}",
                   ErrorCodeName(ended.Error()));
    }

    drag_->Clear();
    EndEdit(applied);
    SyncAll();
}

void CurveView::FinishMarquee(uint32 user) noexcept {
    const Vec2 low{math::Min(pressAt_.x, dragAt_.x), math::Min(pressAt_.y, dragAt_.y)};
    const Vec2 high{math::Max(pressAt_.x, dragAt_.x), math::Max(pressAt_.y, dragAt_.y)};
    const CurveSelectMode mode = ModeFor(user);
    if (mode == CurveSelectMode::Replace) {
        selection_.Clear();
    }

    for (const auto& track : tracks_) {
        const CurveSpace& space = SpaceOf(*track);
        const double end = space.TimeAt(static_cast<double>(high.x));
        for (usize i = track->FirstKeyFrom(space.TimeAt(static_cast<double>(low.x)));
             i < track->keys.Size() && track->keys[i].time <= end; ++i) {
            const double y = space.ValueToPixel(track->keys[i].value);
            if (y < static_cast<double>(low.y) || y > static_cast<double>(high.y)) {
                continue;
            }

            const CurveKeyRef ref{track->id, track->keys[i].handle};
            if (mode == CurveSelectMode::Remove) {
                selection_.Remove(ref);
            } else if (auto changed = mode == CurveSelectMode::Toggle ? selection_.Toggle(ref)
                                                                      : selection_.Add(ref);
                       !changed) {
                Log::Warning(LogCurveInput, "The curve keys could not all be selected: {Error}",
                             ErrorCodeName(changed.Error()));
                SelectionChanged();
                return;
            }
        }
    }

    SelectionChanged();
}

PointerReply CurveView::OnRelease(const PointerEvent& event, Vec2 local) noexcept {
    if (gesture_ == Gesture::None || event.button != button_) {
        return Element::OnPointerEvent(event);
    }

    const Gesture ended = gesture_;
    switch (ended) {
    case Gesture::MoveKeys:
        dragAt_ = local;
        UpdateKeyDrag(event.userId, CurveChange::Interactive);
        gesture_ = Gesture::None;
        EndKeyDrag(true);
        break;
    case Gesture::Marquee:
        dragAt_ = local;
        gesture_ = Gesture::None;
        FinishMarquee(event.userId);
        break;
    case Gesture::PressEmpty:
        gesture_ = Gesture::None;
        // 빈 곳을 그냥 누르면 선택을 지운다.
        if (ModeFor(event.userId) == CurveSelectMode::Replace) {
            ClearSelection();
        }

        break;
    case Gesture::PressMiddle:
        gesture_ = Gesture::None;
        // 넣기만 하고 끌지 않았다.
        insertion_->Clear();
        EndEdit(true);
        break;
    default:
        gesture_ = Gesture::None;
        break;
    }

    InvalidatePaint();
    return {.handled = true, .releaseCapture = true};
}

void CurveView::CancelGesture() noexcept {
    const Gesture ended = gesture_;
    gesture_ = Gesture::None;
    if (ended == Gesture::MoveKeys || (ended == Gesture::PressMiddle && editing_)) {
        EndKeyDrag(false);
    }

    if (ended != Gesture::None) {
        InvalidatePaint();
    }
}

void CurveView::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    CancelGesture();
    Element::OnPointerCaptureLost(source, user, pointer);
}

void CurveView::OnMouseLeave(uint32 user) noexcept {
    SetHovered({});
    Element::OnMouseLeave(user);
}

bool CurveView::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply CurveView::OnKeyEvent(const KeyEvent& key) noexcept {
    if (!initialized_ || key.input.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const input::Key pressed = key.input.key;
    if (pressed == input::Key::Escape) {
        if (gesture_ != Gesture::None) {
            CancelGesture();
            return KeyReply::Handled();
        }

        if (!selection_.IsEmpty()) {
            ClearSelection();
            return KeyReply::Handled();
        }

        return Element::OnKeyEvent(key);
    }

    // 끄는 동안 다른 명령은 받지 않는다(받은 것으로 해 밖의 단축키도 막는다).
    if (gesture_ != Gesture::None) {
        return KeyReply::Handled();
    }

    const bool plain = !key.chord.control && !key.chord.alt && !key.chord.shift;
    const bool command = key.chord.control && !key.chord.alt && !key.chord.shift;
    Result<void> done = Result<void>::Success();
    switch (pressed) {
    case input::Key::F:
        if (!plain) {
            return Element::OnKeyEvent(key);
        }

        FitSelection();
        break;
    case input::Key::Delete:
        if (!plain || selection_.IsEmpty()) {
            return Element::OnKeyEvent(key);
        }

        done = DeleteSelected();
        break;
    case input::Key::Enter:
        if (!plain) {
            return Element::OnKeyEvent(key);
        }

        done = AddKeysAtCurrentTime();
        break;
    case input::Key::A:
        if (!command) {
            return Element::OnKeyEvent(key);
        }

        done = SelectAll();
        break;
    case input::Key::D:
        if (!command) {
            return Element::OnKeyEvent(key);
        }

        ClearSelection();
        break;
    case input::Key::Left:
    case input::Key::Right:
        if (!command || selection_.IsEmpty()) {
            return Element::OnKeyEvent(key);
        }

        done = NudgeSelected(pressed == input::Key::Left ? -1 : 1);
        break;
    default:
        return Element::OnKeyEvent(key);
    }

    if (!done) {
        Log::Warning(LogCurveInput, "A curve command failed: {Error}", ErrorCodeName(done.Error()));
    }

    return KeyReply::Handled();
}

} // namespace rocks::ui
